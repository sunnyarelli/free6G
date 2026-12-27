package context

import (
	"math"
	"sync"
	"testing"

	"github.com/stretchr/testify/require"

	"github.com/free5gc/openapi/models"
	"github.com/free5gc/smf/pkg/factory"
	"github.com/free5gc/util/idgenerator"
)

func nsacTestContext(sst int32, sd string) *SMContext {
	return &SMContext{
		Smf_PDUSess_SmContextCreateData: &models.Smf_PDUSess_SmContextCreateData{
			SNssai: &models.Snssai{Sst: sst, Sd: sd},
		},
	}
}

func resetNsac(t *testing.T, items ...*factory.NsacItem) {
	t.Helper()
	nsac.mu.Lock()
	nsac.counts = map[nsacSlice]uint32{}
	nsac.mu.Unlock()
	ConfigureNsac(items)
	t.Cleanup(func() {
		nsac.mu.Lock()
		nsac.counts = map[nsacSlice]uint32{}
		nsac.mu.Unlock()
		ConfigureNsac(nil)
	})
}

func TestNsacLimitsPduSessionsPerSlice(t *testing.T) {
	resetNsac(t, &factory.NsacItem{SNssai: &models.Snssai{Sst: 1, Sd: "010203"}, MaxPduSessions: 2})

	a, b, c := nsacTestContext(1, "010203"), nsacTestContext(1, "010203"), nsacTestContext(1, "010203")
	require.True(t, NsacAdmit(a))
	require.True(t, NsacAdmit(b))
	require.False(t, NsacAdmit(c), "third PDU session exceeds the maximum of 2")

	count, limit, limited := NsacStatus(&models.Snssai{Sst: 1, Sd: "010203"})
	require.Equal(t, []uint32{2, 2}, []uint32{count, limit})
	require.True(t, limited)

	NsacRelease(a)
	require.True(t, NsacAdmit(c), "a released PDU session frees its place")
}

func TestNsacSlicesAreIndependentAndSdIsCaseInsensitive(t *testing.T) {
	resetNsac(t,
		&factory.NsacItem{SNssai: &models.Snssai{Sst: 1, Sd: "ABCDEF"}, MaxPduSessions: 1},
		&factory.NsacItem{SNssai: &models.Snssai{Sst: 2}, MaxPduSessions: 1},
	)
	require.True(t, NsacAdmit(nsacTestContext(1, "abcdef")))
	require.False(t, NsacAdmit(nsacTestContext(1, "AbCdEf")))
	require.True(t, NsacAdmit(nsacTestContext(2, "")))
	require.False(t, NsacAdmit(nsacTestContext(2, "")))
	// The same SST with a different SD is a different slice.
	require.True(t, NsacAdmit(nsacTestContext(2, "000001")))
}

func TestNsacUnlistedSliceIsNotLimitedOrCounted(t *testing.T) {
	resetNsac(t, &factory.NsacItem{SNssai: &models.Snssai{Sst: 1}, MaxPduSessions: 1})
	for i := 0; i < 10; i++ {
		require.True(t, NsacAdmit(nsacTestContext(3, "")))
	}
	count, _, limited := NsacStatus(&models.Snssai{Sst: 3})
	require.False(t, limited)
	require.Zero(t, count)
	require.True(t, NsacAdmit(&SMContext{}), "an SM context without create data is not subject to NSAC")
}

func TestNsacAdmitAndReleaseAreIdempotent(t *testing.T) {
	resetNsac(t, &factory.NsacItem{SNssai: &models.Snssai{Sst: 1}, MaxPduSessions: 2})
	a := nsacTestContext(1, "")
	require.True(t, NsacAdmit(a))
	require.True(t, NsacAdmit(a))
	count, _, _ := NsacStatus(&models.Snssai{Sst: 1})
	require.Equal(t, uint32(1), count)

	NsacRelease(a)
	NsacRelease(a)
	NsacRelease(nsacTestContext(1, "")) // never admitted
	NsacRelease(nil)
	count, _, _ = NsacStatus(&models.Snssai{Sst: 1})
	require.Zero(t, count)
}

func TestNsacReconfigureKeepsAdmittedSessions(t *testing.T) {
	resetNsac(t, &factory.NsacItem{SNssai: &models.Snssai{Sst: 1}, MaxPduSessions: 3})
	a, b := nsacTestContext(1, ""), nsacTestContext(1, "")
	require.True(t, NsacAdmit(a))
	require.True(t, NsacAdmit(b))

	ConfigureNsac([]*factory.NsacItem{{SNssai: &models.Snssai{Sst: 1}, MaxPduSessions: 1}})
	require.False(t, NsacAdmit(nsacTestContext(1, "")), "already above the lowered maximum")
	NsacRelease(a)
	require.False(t, NsacAdmit(nsacTestContext(1, "")))
	NsacRelease(b)
	require.True(t, NsacAdmit(nsacTestContext(1, "")))
}

func TestNsacConcurrentAdmissionNeverExceedsMaximum(t *testing.T) {
	const limit, workers = 25, 200
	resetNsac(t, &factory.NsacItem{SNssai: &models.Snssai{Sst: 1}, MaxPduSessions: limit})

	var wg sync.WaitGroup
	var mu sync.Mutex
	admitted := 0
	for i := 0; i < workers; i++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			if NsacAdmit(nsacTestContext(1, "")) {
				mu.Lock()
				admitted++
				mu.Unlock()
			}
		}()
	}
	wg.Wait()
	require.Equal(t, limit, admitted)
	count, _, _ := NsacStatus(&models.Snssai{Sst: 1})
	require.Equal(t, uint32(limit), count)
}

func TestRemoveSMContextReleasesNsacPlace(t *testing.T) {
	resetNsac(t, &factory.NsacItem{SNssai: &models.Snssai{Sst: 1, Sd: "112233"}, MaxPduSessions: 1})
	if TeidGenerator == nil { // normally created by InitSmfContext
		TeidGenerator = idgenerator.NewGenerator(1, math.MaxUint32)
	}
	sm := NewSMContext("imsi-208930000000101", 7)
	require.NotNil(t, sm)
	sm.Smf_PDUSess_SmContextCreateData = &models.Smf_PDUSess_SmContextCreateData{
		SNssai: &models.Snssai{Sst: 1, Sd: "112233"},
	}
	require.True(t, NsacAdmit(sm))
	require.False(t, NsacAdmit(nsacTestContext(1, "112233")))

	RemoveSMContext(sm.Ref)
	require.True(t, NsacAdmit(nsacTestContext(1, "112233")))
}
