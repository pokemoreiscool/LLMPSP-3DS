#include "platform.h"

#include <pspiofilemgr.h>

PlatformFile platform_file_open_read(const char *path) {
    return sceIoOpen(path, PSP_O_RDONLY, 0777);
}

int64_t platform_file_seek(PlatformFile file, int64_t offset) {
    return sceIoLseek32(file, (int)offset, PSP_SEEK_SET);
}

int platform_file_read(PlatformFile file, void *buffer, size_t bytes) {
    return sceIoRead(file, buffer, bytes);
}

void platform_file_close(PlatformFile file) {
    sceIoClose(file);
}
