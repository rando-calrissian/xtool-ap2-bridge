// Prints the Home Assistant discovery messages, one topic and one payload per line.
#include "ha_discovery.h"
#include <cstdio>
int main() { for (auto &m : ha::discovery("ap2", "ap2_test")) printf("%s\n%s\n", m.topic.c_str(), m.payload.c_str()); }
