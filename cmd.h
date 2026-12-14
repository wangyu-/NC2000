#pragma once

#include "comm.h"

extern string udp_msg;
extern std::mutex g_mutex;

void handle_cmd(string str);
void clear_cmds();

bool has_message();
void push_message(string msg);
string get_message();
string peek_message();
void consume_message(const string &msg);
