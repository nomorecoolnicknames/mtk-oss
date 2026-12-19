// SPDX-License-Identifier: Apache-2.0
/*
 * The MTK RIL ABI implemented here: request/unsol ids, response structures
 * and the RIL_EnvSocket/RIL_RadioFunctionsSocket contract.  The layouts and
 * enumerator values come from vendor/mediatek/include/telephony/ril.h in the
 * Android 11 tree; libril parses the responses by these exact sizes.
 */
#ifndef MTKOSS_RIL_TYPES_H
#define MTKOSS_RIL_TYPES_H

#include <stddef.h>

#define RIL_VERSION 10 /* vendor ril.h:86 */

typedef void* RIL_Token;

typedef enum {
    RIL_SOCKET_1 = 0,
    RIL_SOCKET_2 = 1,
    RIL_SOCKET_NUM,
    IMS_RIL_SOCKET_1 = RIL_SOCKET_NUM,
    RIL_SOCKET_NUM_TOTAL
} RIL_SOCKET_ID; /* vendor ril.h:109-119, SIM_COUNT == 2 */

typedef enum {
    RIL_E_SUCCESS = 0,
    RIL_E_RADIO_NOT_AVAILABLE = 1,
    RIL_E_GENERIC_FAILURE = 2,
    RIL_E_PASSWORD_INCORRECT = 3,
    RIL_E_SIM_PIN2 = 4,
    RIL_E_SIM_PUK2 = 5,
    RIL_E_REQUEST_NOT_SUPPORTED = 6,
    RIL_E_CANCELLED = 7,
    RIL_E_OP_NOT_ALLOWED_DURING_VOICE_CALL = 8,
    RIL_E_SIM_ABSENT = 11,
    RIL_E_SIM_BUSY = 14,
    RIL_E_MODE_NOT_SUPPORTED = 13,
    RIL_E_ILLEGAL_SIM_OR_ME = 15,
    RIL_E_MISSING_RESOURCE = 16,
    RIL_E_INVALID_ARGUMENTS = 44
} RIL_Errno;

typedef enum {
    RADIO_STATE_OFF = 0,
    RADIO_STATE_UNAVAILABLE = 1,
    RADIO_STATE_ON = 10 /* vendor ril.h: RADIO_STATE_ON is 10, not 2 */
} RIL_RadioState;

/* vendor ril.h RIL_RegState */
typedef enum {
    RIL_REG_NOT_REGISTERED_OR_SEARCHING = 0,
    RIL_REG_REGISTERED_HOME = 1,
    RIL_REG_NOT_REGISTERED_SEARCHING = 2,
    RIL_REG_DENIED = 3,
    RIL_REG_UNKNOWN = 4,
    RIL_REG_REGISTERED_ROAMING = 5
} RIL_RegState;

/* vendor ril.h RIL_CallState */
typedef enum {
    RIL_CALL_ACTIVE = 0,
    RIL_CALL_HOLDING = 1,
    RIL_CALL_DIALING = 2,
    RIL_CALL_ALERTING = 3,
    RIL_CALL_INCOMING = 4,
    RIL_CALL_WAITING = 5
} RIL_CallState;

/* vendor ril.h card, app, pin and app-type enums */
typedef enum {
    RIL_CARDSTATE_ABSENT = 0,
    RIL_CARDSTATE_PRESENT = 1,
    RIL_CARDSTATE_ERROR = 2,
    RIL_CARDSTATE_RESTRICTED = 3
} RIL_CardState;

typedef enum {
    RIL_APPSTATE_UNKNOWN = 0,
    RIL_APPSTATE_DETECTED = 1,
    RIL_APPSTATE_PIN = 2,
    RIL_APPSTATE_PUK = 3,
    RIL_APPSTATE_SUBSCRIPTION_PERSO = 4,
    RIL_APPSTATE_READY = 5
} RIL_AppState;

typedef enum {
    RIL_PINSTATE_UNKNOWN = 0,
    RIL_PINSTATE_ENABLED_NOT_VERIFIED = 1,
    RIL_PINSTATE_ENABLED_VERIFIED = 2,
    RIL_PINSTATE_DISABLED = 3,
    RIL_PINSTATE_ENABLED_BLOCKED = 4,
    RIL_PINSTATE_ENABLED_PERM_BLOCKED = 5
} RIL_PinState;

typedef enum {
    RIL_APPTYPE_UNKNOWN = 0,
    RIL_APPTYPE_SIM = 1,
    RIL_APPTYPE_USIM = 2,
    RIL_APPTYPE_RUIM = 3,
    RIL_APPTYPE_CSIM = 4,
    RIL_APPTYPE_ISIM = 5
} RIL_AppType;

#define RIL_CARD_MAX_APPS 8

typedef enum {
    RIL_PERSOSUBSTATE_UNKNOWN = 0,
    RIL_PERSOSUBSTATE_IN_PROGRESS = 1,
    RIL_PERSOSUBSTATE_READY = 2,
    RIL_PERSOSUBSTATE_SIM_NETWORK = 3,
    RIL_PERSOSUBSTATE_SIM_NETWORK_SUBSET = 4,
    RIL_PERSOSUBSTATE_SIM_CORPORATE = 5,
    RIL_PERSOSUBSTATE_SIM_SERVICE_PROVIDER = 6,
    RIL_PERSOSUBSTATE_SIM_SIM = 7,
    RIL_PERSOSUBSTATE_SIM_NETWORK_PUK = 8,
    RIL_PERSOSUBSTATE_SIM_NETWORK_SUBSET_PUK = 9,
    RIL_PERSOSUBSTATE_SIM_CORPORATE_PUK = 10,
    RIL_PERSOSUBSTATE_SIM_SERVICE_PROVIDER_PUK = 11,
    RIL_PERSOSUBSTATE_SIM_SIM_PUK = 12
} RIL_PersoSubstate;

typedef struct {
    RIL_AppType app_type;
    RIL_AppState app_state;
    RIL_PersoSubstate perso_substate;
    char* aid_ptr;
    char* app_label_ptr;
    int pin1_replaced;
    RIL_PinState pin1;
    RIL_PinState pin2;
} RIL_AppStatus; /* vendor ril.h RIL_AppStatus */

typedef struct {
    RIL_CardState card_state;
    RIL_PinState universal_pin_state;
    int gsm_umts_subscription_app_index;
    int cdma_subscription_app_index;
    int ims_subscription_app_index; /* v6 only field */
    int num_applications;
    RIL_AppStatus applications[RIL_CARD_MAX_APPS];
} RIL_CardStatus_v6;

typedef struct {
    int signalStrength;
    int bitErrorRate;
} RIL_GW_SignalStrength;

typedef struct {
    int signalStrength;
    int rsrp;
    int rsrq;
    int rssnr;
    int cqi;
    int timingAdvance;
} RIL_LTE_SignalStrength_v8;

typedef struct {
    int rscp;
} RIL_TD_SCDMA_SignalStrength;

typedef struct {
    int signalStrength;
    int ecno;
} RIL_CDMA_SignalStrength;

typedef struct {
    int signalStrength;
    int ecno;
    int signalNoiseRatio;
} RIL_EVDO_SignalStrength;

typedef struct {
    RIL_GW_SignalStrength GW_SignalStrength;
    RIL_CDMA_SignalStrength CDMA_SignalStrength;
    RIL_EVDO_SignalStrength EVDO_SignalStrength;
    RIL_LTE_SignalStrength_v8 LTE_SignalStrength;
    RIL_TD_SCDMA_SignalStrength TD_SCDMA_SignalStrength;
} RIL_SignalStrength_v10;

typedef struct {
    RIL_CallState state;
    int index;
    int toa;
    char isMpty;
    char isMT;
    char als;
    char isVoice;
    char isVoicePrivacy;
    char* number;
    int numberPresentation;
    char* name;
    int namePresentation;
    void* uusInfo;
} RIL_Call;

typedef struct {
    char* address;
    int clir;
    void* uusInfo;
} RIL_Dial;

typedef struct {
    int messageRef;
    char* ackPDU;
    int errorCode;
} RIL_SMS_Response;

/* RIL_Data_Call_Response_v11 with the MTK tail fields; librilmtk expects
 * 0x12c8 bytes and reads eran_type at 0x12c4 (SPEC.md §16). */
typedef struct {
    int status;
    int suggestedRetryTime;
    int cid;
    int active;
    char* type;
    char* ifname;
    char* addresses;
    char* dnses;
    char* gateways;
    char* pcscf;
    int mtu;
    int concatenateNum;
    void* concatenate;
    /* RIL_Dedicate_Data_Call_Struct is 0x1290 bytes on the 32-bit ABI. */
    unsigned char defaultBearer[0x1290];
    int eran_type;
} RIL_Data_Call_Response_v11;

typedef struct {
    int command;
    int fileid;
    char* path;
    int p1;
    int p2;
    int p3;
    char* data;
    char* pin2;
    char* aid;
} RIL_SIM_IO_v6;

typedef struct {
    int sessionid;
    int cla;
    int instruction;
    int p1;
    int p2;
    int p3;
    char* data;
} RIL_SIM_APDU;

typedef struct {
    int authContext;
    char* authData;
    char* aid;
} RIL_SimAuthentication;

/* RIL_SetupDataCall as the vendor RIL reads it: pointer at 0x10 is the
 * roaming protocol, int at 0x14 authtype (vendor ril.h:6494-6521). */
typedef struct {
    int radioTech;
    char* profile;
    char* apn;
    char* user;
    char* password;
    char* roamingProtocol;
    int authtype;
    char* protocol;
    int cid;
    int active;
    char* ifname;
    char* addresses;
    char* dnses;
    char* gateways;
    char* pcscf;
} RIL_SetupDataCall;

/* rild's side of the ABI: RIL_EnvSocket (vendor ril.h:6570-6616) and
 * RIL_RadioFunctionsSocket (vendor ril.h:6485-6492). */
typedef int RILChannelId;
typedef void (*RIL_TimedCallback)(void* param);

struct timeval;

struct RIL_EnvSocket {
    void (*OnRequestComplete)(RIL_Token t, RIL_Errno e, void* response, size_t responselen);
    void (*OnUnsolicitedResponse)(int unsolResponse, const void* data, size_t datalen,
                                  RIL_SOCKET_ID socket_id);
    void (*RequestTimedCallback)(RIL_TimedCallback callback, void* param,
                                 const struct timeval* relativeTime);
    void (*RequestProxyTimedCallback)(RIL_TimedCallback callback, void* param,
                                      const struct timeval* relativeTime, int proxyId);
    RILChannelId (*QueryMyChannelId)(RIL_Token t);
    int (*QueryMyProxyIdByThread)(void);
};

struct RIL_RadioFunctionsSocket {
    int version;
    void (*onRequest)(int request, void* data, size_t datalen, RIL_Token t,
                      RIL_SOCKET_ID socket_id);
    RIL_RadioState (*onStateRequest)(RIL_SOCKET_ID socket_id);
    int (*supports)(int requestCode);
    void (*onCancel)(RIL_Token t);
    const char* (*getVersion)(void);
};

/* Channel identifiers, vendor ril.h:349-382; six per socket set. */
typedef enum {
    RIL_URC = 0,
    RIL_CMD_1,
    RIL_CMD_2,
    RIL_CMD_3,
    RIL_CMD_4,
    RIL_ATCI,
    RIL_CHANNEL_OFFSET,

    RIL_URC2 = RIL_CHANNEL_OFFSET,
    RIL_CMD2_1,
    RIL_CMD2_2,
    RIL_CMD2_3,
    RIL_CMD2_4,
    RIL_ATCI2,

    RIL_CHANNEL_SET3_OFFSET,
    RIL_URC3 = RIL_CHANNEL_SET3_OFFSET,
    RIL_CMD3_1,
    RIL_CMD3_2,
    RIL_CMD3_3,
    RIL_CMD3_4,
    RIL_ATCI3,

    RIL_CHANNEL_SET4_OFFSET,
    RIL_URC4 = RIL_CHANNEL_SET4_OFFSET,
    RIL_CMD4_1,
    RIL_CMD4_2,
    RIL_CMD4_3,
    RIL_CMD4_4,
    RIL_ATCI4,

    RIL_SUPPORT_CHANNELS
} RIL_ChannelId_values;

/* Request ids from vendor ril.h. */
#define RIL_REQUEST_GET_SIM_STATUS 1
#define RIL_REQUEST_ENTER_SIM_PIN 2
#define RIL_REQUEST_ENTER_SIM_PUK 3
#define RIL_REQUEST_ENTER_SIM_PIN2 4
#define RIL_REQUEST_ENTER_SIM_PUK2 5
#define RIL_REQUEST_CHANGE_SIM_PIN 6
#define RIL_REQUEST_CHANGE_SIM_PIN2 7
#define RIL_REQUEST_ENTER_NETWORK_DEPERSONALIZATION 8
#define RIL_REQUEST_GET_CURRENT_CALLS 9
#define RIL_REQUEST_DIAL 10
#define RIL_REQUEST_GET_IMSI 11
#define RIL_REQUEST_HANGUP 12
#define RIL_REQUEST_HANGUP_WAITING_OR_BACKGROUND 13
#define RIL_REQUEST_HANGUP_FOREGROUND_RESUME_BACKGROUND 14
#define RIL_REQUEST_SWITCH_WAITING_OR_HOLDING_AND_ACTIVE 15
#define RIL_REQUEST_SWITCH_HOLDING_AND_ACTIVE 15
#define RIL_REQUEST_CONFERENCE 16
#define RIL_REQUEST_UDUB 17
#define RIL_REQUEST_SIGNAL_STRENGTH 19
#define RIL_REQUEST_VOICE_REGISTRATION_STATE 20
#define RIL_REQUEST_DATA_REGISTRATION_STATE 21
#define RIL_REQUEST_OPERATOR 22
#define RIL_REQUEST_RADIO_POWER 23
#define RIL_REQUEST_DTMF 24
#define RIL_REQUEST_SEND_SMS 25
#define RIL_REQUEST_SEND_SMS_EXPECT_MORE 26
#define RIL_REQUEST_SETUP_DATA_CALL 27
#define RIL_REQUEST_SIM_IO 28
#define RIL_REQUEST_SEND_USSD 29
#define RIL_REQUEST_CANCEL_USSD 30
#define RIL_REQUEST_GET_CLIR 31
#define RIL_REQUEST_SET_CLIR 32
#define RIL_REQUEST_QUERY_CALL_FORWARD_STATUS 33
#define RIL_REQUEST_SET_CALL_FORWARD 34
#define RIL_REQUEST_QUERY_CALL_WAITING 35
#define RIL_REQUEST_SET_CALL_WAITING 36
#define RIL_REQUEST_SET_MUTE 53
#define RIL_REQUEST_GET_MUTE 54
#define RIL_REQUEST_SET_SUPP_SVC_NOTIFICATION 62
#define RIL_REQUEST_EXPLICIT_CALL_TRANSFER 72
#define RIL_REQUEST_SMS_ACKNOWLEDGE 37
#define RIL_REQUEST_ANSWER 40
#define RIL_REQUEST_DEACTIVATE_DATA_CALL 41
#define RIL_REQUEST_QUERY_FACILITY_LOCK 42
#define RIL_REQUEST_SET_FACILITY_LOCK 43
#define RIL_REQUEST_CHANGE_BARRING_PASSWORD 44
#define RIL_REQUEST_QUERY_NETWORK_SELECTION_MODE 45
#define RIL_REQUEST_SET_NETWORK_SELECTION_AUTOMATIC 46
#define RIL_REQUEST_SET_NETWORK_SELECTION_MANUAL 47
#define RIL_REQUEST_QUERY_AVAILABLE_NETWORKS 48
#define RIL_REQUEST_DTMF_START 49
#define RIL_REQUEST_DTMF_STOP 50
#define RIL_REQUEST_LAST_CALL_FAIL_CAUSE 18
#define RIL_REQUEST_GET_PREFERRED_NETWORK_TYPE 74
#define RIL_REQUEST_SET_PREFERRED_NETWORK_TYPE 73
#define RIL_REQUEST_WRITE_SMS_TO_SIM 63
#define RIL_REQUEST_DELETE_SMS_ON_SIM 64
#define RIL_REQUEST_QUERY_CLIP 55
#define RIL_REQUEST_GET_IMEI 38
#define RIL_REQUEST_SET_RADIO_CAPABILITY 131
#define RIL_REQUEST_SET_LOCATION_UPDATES 76
#define RIL_REQUEST_SET_UNSOL_CELL_INFO_LIST_RATE 110
#define RIL_REQUEST_GET_NEIGHBORING_CELL_IDS 75
#define RIL_REQUEST_GET_CELL_INFO_LIST 109
#define RIL_REQUEST_SIM_TRANSMIT_APDU_BASIC 114
#define RIL_REQUEST_SIM_OPEN_CHANNEL 115
#define RIL_REQUEST_SIM_CLOSE_CHANNEL 116
#define RIL_REQUEST_SIM_TRANSMIT_APDU_CHANNEL 117
#define RIL_REQUEST_SIM_AUTHENTICATION 125
#define RIL_REQUEST_SET_INITIAL_ATTACH_APN 111
#define RIL_REQUEST_ALLOW_DATA 123
#define RIL_REQUEST_SCREEN_STATE 61
#define RIL_REQUEST_GET_RADIO_CAPABILITY 130
#define RIL_REQUEST_BASEBAND_VERSION 51
#define RIL_REQUEST_GET_IMEISV 39
#define RIL_REQUEST_SEPARATE_CONNECTION 52
#define RIL_REQUEST_EXIT_EMERGENCY_CALLBACK_MODE 99
#define RIL_REQUEST_GET_SMSC_ADDRESS 100
#define RIL_REQUEST_SET_SMSC_ADDRESS 101
#define RIL_REQUEST_REPORT_SMS_MEMORY_STATUS 102
#define RIL_REQUEST_REPORT_STK_SERVICE_IS_RUNNING 103
#define RIL_REQUEST_ACKNOWLEDGE_INCOMING_GSM_SMS_WITH_PDU 106
#define RIL_REQUEST_VOICE_RADIO_TECH 108
#define RIL_REQUEST_DATA_CALL_LIST 57
#define RIL_REQUEST_LAST_DATA_CALL_FAIL_CAUSE 56
#define RIL_REQUEST_SET_BAND_MODE 65
#define RIL_REQUEST_QUERY_AVAILABLE_BAND_MODE 66
#define RIL_REQUEST_STK_SEND_ENVELOPE_COMMAND 69
#define RIL_REQUEST_STK_SEND_TERMINAL_RESPONSE 70
#define RIL_REQUEST_STK_HANDLE_CALL_SETUP_REQUESTED_FROM_SIM 71
#define RIL_REQUEST_STK_SEND_ENVELOPE_WITH_STATUS 107
#define RIL_REQUEST_SET_TTY_MODE 80
#define RIL_REQUEST_GSM_GET_BROADCAST_SMS_CONFIG 89
#define RIL_REQUEST_GSM_SET_BROADCAST_SMS_CONFIG 90
#define RIL_REQUEST_GSM_SMS_BROADCAST_ACTIVATION 91
#define RIL_REQUEST_IMS_REGISTRATION_STATE 112
#define RIL_REQUEST_RESET_RADIO 58

typedef struct {
    int version;
    int session;
    int phase;
    int rat;
    char logicalModemUuid[64];
    int status;
} RIL_RadioCapability;

/* Unsolicited response ids from vendor ril.h. */
#define RIL_REQUEST_MODEM_POWEROFF 2010
#define RIL_REQUEST_MODEM_POWERON 2028
#define RIL_UNSOL_RESPONSE_RADIO_STATE_CHANGED 1000
#define RIL_UNSOL_RESPONSE_CALL_STATE_CHANGED 1001
#define RIL_UNSOL_RESPONSE_VOICE_NETWORK_STATE_CHANGED 1002
#define RIL_UNSOL_RESPONSE_NEW_SMS 1003
#define RIL_UNSOL_RESPONSE_NEW_SMS_STATUS_REPORT 1004
#define RIL_UNSOL_RESPONSE_NEW_SMS_ON_SIM 1007
#define RIL_UNSOL_NITZ_TIME_RECEIVED 1008
#define RIL_UNSOL_SIGNAL_STRENGTH 1009
#define RIL_UNSOL_SUPP_SVC_NOTIFICATION 1011
#define RIL_UNSOL_SIM_SMS_STORAGE_FULL 1016
#define RIL_UNSOL_CALL_RING 1018
#define RIL_UNSOL_OEM_HOOK_RAW 1028
#define RIL_UNSOL_VOICE_RADIO_TECH_CHANGED 1035
#define RIL_UNSOL_RESTRICTED_STATE_CHANGED 1023
#define RIL_UNSOL_DATA_CALL_LIST_CHANGED 1010
#define RIL_UNSOL_RESPONSE_SIM_STATUS_CHANGED 1019
#define RIL_UNSOL_RESPONSE_NEW_BROADCAST_SMS 1021
#define RIL_UNSOL_RIL_CONNECTED 1034
#define RIL_UNSOL_RADIO_CAPABILITY 1042
#define RIL_UNSOL_CELL_INFO_LIST 1036
#define RIL_UNSOL_ON_USSD 1006
#define RIL_UNSOL_SIM_REFRESH 1017
#define RIL_UNSOL_STK_PROACTIVE_COMMAND 1013

#endif /* MTKOSS_RIL_TYPES_H */
