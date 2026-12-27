package context

import (
	"strings"
	"sync"

	"github.com/free5gc/openapi/models"
	"github.com/free5gc/smf/internal/logger"
	"github.com/free5gc/smf/pkg/factory"
)

// Network Slice Admission Control (NSAC), TS 23.501 clause 5.15.11.
//
// NSAC limits the number of PDU sessions per S-NSSAI. In a full deployment the SMF asks an
// NSACF (TS 29.536) before establishing each PDU session of a slice subject to NSAC. This
// SMF enforces the same maximum locally, as an NSACF co-located with the SMF would for the
// PDU sessions this SMF serves: an establishment that would exceed the configured maximum
// is rejected with 5GSM cause #69 "insufficient resources for specific slice"
// (TS 24.501 clause 6.4.1.4.2), and the count drops again when the PDU session is released.

// Cause5GSMInsufficientResourcesForSpecificSlice is 5GSM cause #69 (TS 24.501 Table 9.11.4.2.1).
const Cause5GSMInsufficientResourcesForSpecificSlice uint8 = 69

type nsacSlice struct {
	sst int32
	sd  string // lower case; "" when the S-NSSAI has no SD
}

func nsacKey(sst int32, sd string) nsacSlice {
	return nsacSlice{sst: sst, sd: strings.ToLower(sd)}
}

type nsacTable struct {
	mu     sync.Mutex
	limits map[nsacSlice]uint32
	counts map[nsacSlice]uint32
}

var nsac = nsacTable{
	limits: map[nsacSlice]uint32{},
	counts: map[nsacSlice]uint32{},
}

// ConfigureNsac installs the per-slice maximum number of PDU sessions. Slices that are not
// listed are not subject to NSAC. Sessions already admitted stay counted.
func ConfigureNsac(items []*factory.NsacItem) {
	nsac.mu.Lock()
	defer nsac.mu.Unlock()
	nsac.limits = make(map[nsacSlice]uint32, len(items))
	for _, item := range items {
		if item == nil || item.SNssai == nil {
			continue
		}
		key := nsacKey(item.SNssai.Sst, item.SNssai.Sd)
		nsac.limits[key] = item.MaxPduSessions
		logger.CtxLog.Infof("NSAC: S-NSSAI[sst: %d, sd: %s] limited to %d PDU sessions",
			key.sst, key.sd, item.MaxPduSessions)
	}
}

// NsacAdmit counts the PDU session of smContext against its slice's maximum. It returns
// false, and counts nothing, if the slice is already at its maximum. A session of a slice
// without a maximum is always admitted and not counted. Admitting the same SM context
// twice counts it once.
func NsacAdmit(smContext *SMContext) bool {
	if smContext == nil || smContext.Smf_PDUSess_SmContextCreateData == nil || smContext.SNssai == nil {
		return true
	}
	key := nsacKey(smContext.SNssai.Sst, smContext.SNssai.Sd)

	nsac.mu.Lock()
	defer nsac.mu.Unlock()
	if smContext.nsacSlice != nil {
		return true
	}
	limit, limited := nsac.limits[key]
	if !limited {
		return true
	}
	if nsac.counts[key] >= limit {
		return false
	}
	nsac.counts[key]++
	smContext.nsacSlice = &key
	return true
}

// NsacRelease returns the PDU session of smContext to its slice. It is safe to call more
// than once and on SM contexts that were never admitted.
func NsacRelease(smContext *SMContext) {
	if smContext == nil {
		return
	}
	nsac.mu.Lock()
	defer nsac.mu.Unlock()
	key := smContext.nsacSlice
	if key == nil {
		return
	}
	smContext.nsacSlice = nil
	if nsac.counts[*key] > 0 {
		nsac.counts[*key]--
	}
	if nsac.counts[*key] == 0 {
		delete(nsac.counts, *key)
	}
}

// NsacStatus reports the number of admitted PDU sessions of a slice and its maximum;
// limited is false if the slice is not subject to NSAC.
func NsacStatus(snssai *models.Snssai) (count, limit uint32, limited bool) {
	if snssai == nil {
		return 0, 0, false
	}
	key := nsacKey(snssai.Sst, snssai.Sd)
	nsac.mu.Lock()
	defer nsac.mu.Unlock()
	limit, limited = nsac.limits[key]
	return nsac.counts[key], limit, limited
}
