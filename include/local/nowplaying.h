#pragma once

#include <stddef.h>

void nowplaying_init(void);
int nowplaying_fd(void);
void nowplaying_request(void);
void nowplaying_collect(void);
void nowplaying_get(char *out, size_t len);
