// SPDX-License-Identifier: Apache-2.0
/* One AT channel: a tty plus a reader thread; see atchannel.c and SPEC.md §5. */
#ifndef MTKOSS_RIL_ATCHANNEL_H
#define MTKOSS_RIL_ATCHANNEL_H

#include <stddef.h>

#define AT_OK 0
#define AT_ERROR 1
#define AT_TIMEOUT 2

#define AT_TIMEOUT_MS 5000
#define AT_SMS_TIMEOUT_MS 30000

typedef struct ATChannel ATChannel;
typedef struct ATResponse ATResponse;

/* called for every line on the channel that does not belong to a command */
typedef void (*ATUnsolHandler)(const char* line, void* ctx);

int at_channel_open(ATChannel** out, const char* name, const char* path, ATUnsolHandler unsol,
                    void* ctx);
int at_channel_close(ATChannel* c);
const char* at_channel_name(ATChannel* c);

int at_send_command(ATChannel* c, const char* cmd);
int at_send_command_singleline(ATChannel* c, const char* cmd, const char* prefix, ATResponse** out);
int at_send_command_multiline(ATChannel* c, const char* cmd, const char* prefix, ATResponse** out);
/* RIL_REQUEST_SEND_SMS: AT+CMGS=<octets>, then the PDU after the "> " prompt */
int at_send_sms_pdu(ATChannel* c, int tpdu_octets, const char* pdu_hex, ATResponse** out);

void at_response_free(ATResponse* r);
int at_response_count(const ATResponse* r);
const char* at_response_line(const ATResponse* r, int i);

#endif /* MTKOSS_RIL_ATCHANNEL_H */
