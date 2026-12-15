/*
 * msg_proto.h - the native message-passing protocol between
 * the diagnostics (definitions) service and the cockpit face,
 * for GhostScan QNX.
 *
 * Native message passing is THE data path in this build
 * (concept record, 2026-11-21 addendum): the face asks, the
 * service answers, over QNX channels with MsgSend /
 * MsgReceive / MsgReply. This header is the shape of those
 * messages. On target, each struct below is the body of one
 * MsgSend (request) and its MsgReply (reply), and the header's
 * type field is the message type the receiver switches on.
 * (Comments only - no QNX headers here.)
 *
 * Two exchanges exist, and they are both PULL, in keeping with
 * the presentation law:
 *
 *   DTC_LOOKUP    the face holds a raw code (from a PPS digest,
 *                 a stored list, a scan) and asks the service
 *                 what it means. The reply carries the whole
 *                 definition - or, for a code with no definition
 *                 on file, the honest classification (system
 *                 letter + scope) so the face can still answer
 *                 truthfully instead of showing a bare code.
 *
 *   STATE_DIGEST  the face asks for the headline: how many
 *                 codes in each set, the few live values a
 *                 gauge cluster always shows, and the flags
 *                 that change what the dash draws. The full
 *                 state lives on the bus contract and in PPS;
 *                 the digest is the cheap summary the face
 *                 polls.
 *
 * Two pulses exist: MSG_PULSE_TAMPER_CODE and
 * MSG_PULSE_AIRBAG_CODE. On target they are sent with
 * MsgSendPulse() to a channel the face owns, so the two legal
 * pushes in the system - the tamper alert and the airbag
 * deployment - can wake the face without a polling loop. They
 * carry no payload; the face pulls the details from the PPS
 * alerts object.
 *
 * Wire discipline matches bus_contract.h: fixed-size,
 * fixed-layout structs, explicit widths, no pointers. The
 * string arrays in the lookup reply are sized from the
 * definitions layer's real limits, measured on the chunk-1
 * table (system max 37 chars, meaning max 192, check-first
 * max 170) with headroom for the table to grow:
 *   system 48, meaning 224, check-first 192 (all incl. NUL).
 * If a future definition outgrows a field, the service
 * truncates at a word boundary and the sizes here get bumped
 * with MSG_PROTO_VERSION - never silently.
 *
 * Portable C99: no QNX headers, no OS calls.
 */
#ifndef MSG_PROTO_H
#define MSG_PROTO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MSG_PROTO_VERSION ((uint16_t)1)

/* Message type ids (the receiver's switch values). The 0x41xx
 * range is this protocol's; on target these sit above QNX's
 * own _IO_* message types. */
typedef enum {
    MSG_DTC_LOOKUP_REQ = 0x4100,
    MSG_DTC_LOOKUP_REPLY,
    MSG_STATE_DIGEST_REQ,
    MSG_STATE_DIGEST_REPLY
} msg_type_t;

/* The pulse codes. On target: QNX pulse codes inside the
 * user-available range, delivered by MsgSendPulse(). */
#define MSG_PULSE_TAMPER_CODE 0x40
#define MSG_PULSE_AIRBAG_CODE 0x41

/* Reply string capacities, sized from dtc_defs (see above). */
#define MSG_SYSTEM_CHARS     48
#define MSG_MEANING_CHARS    224
#define MSG_CHECK_FIRST_CHARS 192

/* Status codes for message replies. */
typedef enum {
    MSG_STATUS_OK = 0,
    MSG_STATUS_ERR_MALFORMED,   /* request failed validation     */
    MSG_STATUS_ERR_BAD_VERSION
} msg_status_t;

/* Every message, both ways, starts with this header. */
typedef struct {
    uint16_t type;              /* a msg_type_t value              */
    uint16_t version;           /* MSG_PROTO_VERSION               */
    uint32_t seq;               /* echoed by the reply             */
} msg_header_t;

/* --- DTC_LOOKUP ---------------------------------------------------- */

typedef struct {
    msg_header_t hdr;
    char         code[6];       /* the code as asked, any case     */
    uint8_t      reserved[2];
} msg_dtc_lookup_req_t;

typedef struct {
    msg_header_t hdr;
    uint16_t     found;         /* 1 = definition on file          */
    uint16_t     severity;      /* a dtc_severity_t value; when
                                   found == 0, the severity of the
                                   honest answer is INFO - the field
                                   still carries a valid value      */
    uint16_t     scope;         /* a dtc_scope_t value - the
                                   classification, always filled    */
    uint8_t      letter;        /* 'P', 'C', 'B' or 'U', always
                                   filled for a well-formed code    */
    uint8_t      reserved;
    char         code[6];       /* canonical code, echoed          */
    uint8_t      reserved2[2];
    char         system[MSG_SYSTEM_CHARS];
    char         meaning[MSG_MEANING_CHARS];       /* empty if !found */
    char         check_first[MSG_CHECK_FIRST_CHARS];/* empty if !found */
} msg_dtc_lookup_reply_t;

/* --- STATE_DIGEST ---------------------------------------------------- */

typedef struct {
    msg_header_t hdr;
} msg_state_digest_req_t;

typedef struct {
    msg_header_t hdr;
    uint16_t     status;        /* a msg_status_t value            */
    uint16_t     reserved;
    uint32_t     tick;
    uint32_t     stored_count;
    uint32_t     pending_count;
    uint32_t     permanent_count;
    uint32_t     reserved2;     /* keeps the doubles aligned       */
    double       rpm;
    double       speed_kmh;
    double       coolant_c;
    double       voltage;
    uint8_t      tamper_raised;
    uint8_t      engine_running;
    uint8_t      doors_locked;
    uint8_t      wipers;        /* a vs_wipers_t value             */
    uint32_t     reserved_tail;
} msg_state_digest_reply_t;

#ifdef __cplusplus
}
#endif

#endif /* MSG_PROTO_H */
