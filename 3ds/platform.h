#ifndef LLMPSP_PLATFORM_H
#define LLMPSP_PLATFORM_H

#include <stddef.h>
#include <stdint.h>

typedef int PlatformFile;

#define PLATFORM_FILE_INVALID (-1)

PlatformFile platform_file_open_read(const char *path);
int64_t platform_file_seek(PlatformFile file, int64_t offset);
int platform_file_read(PlatformFile file, void *buffer, size_t bytes);
void platform_file_close(PlatformFile file);

#endif
