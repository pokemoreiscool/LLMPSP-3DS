#include "platform.h"

#include <fcntl.h>
#include <unistd.h>

PlatformFile platform_file_open_read(const char *path) {
    return open(path, O_RDONLY);
}

int64_t platform_file_seek(PlatformFile file, int64_t offset) {
    return lseek(file, (off_t)offset, SEEK_SET);
}

int platform_file_read(PlatformFile file, void *buffer, size_t bytes) {
    ssize_t count = read(file, buffer, bytes);
    return count < 0 ? -1 : (int)count;
}

void platform_file_close(PlatformFile file) {
    close(file);
}
