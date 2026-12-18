// SPDX-License-Identifier: Apache-2.0
/* AT response line tokenizer; see at_tok.c and SPEC.md §5. */
#ifndef MTKOSS_RIL_AT_TOK_H
#define MTKOSS_RIL_AT_TOK_H

int at_tok_start(char** p_cur);
int at_tok_char(char** p_cur);
int at_tok_hasmore(char** p_cur);
int at_tok_nextint(char** p_cur, int* p_out);
int at_tok_nexthexint(char** p_cur, int* p_out);
int at_tok_nextbool(char** p_cur, char* p_out);
int at_tok_nextstr(char** p_cur, char** p_out);

#endif /* MTKOSS_RIL_AT_TOK_H */
