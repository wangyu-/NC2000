#pragma once
#include <string>
#include <cstdint>

extern bool headless_mode;
extern std::string headless_script;
extern uint64_t headless_max_ms;

void headless_main();
