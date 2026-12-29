#include "log.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static void write_log_message(int output_fd, const char *message, size_t length) {
    struct stat file_info;
    if (fstat(output_fd, &file_info) != 0) {
        return;
    }

    if (S_ISSOCK(file_info.st_mode)) {
        (void)send(output_fd, message, length, MSG_DONTWAIT | MSG_NOSIGNAL);
        return;
    }

    if (S_ISREG(file_info.st_mode)) {
        // shares the stream's current file position
        (void)write(output_fd, message, length);
        return;
    }

    // reopening gives this descriptor its own blocking mode
    char path[64];
    snprintf(path, sizeof(path), "/proc/self/fd/%d", output_fd);
    const int nonblocking_fd = open(path, O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOCTTY);
    if (nonblocking_fd < 0) {
        return;
    }
    (void)write(nonblocking_fd, message, length);
    close(nonblocking_fd);
}

void norns_log(FILE *stream, const char *format, ...) {
    const int saved_errno = errno;
    const int output_fd = fileno(stream);
    char *message;
    va_list args;
    va_start(args, format);
    const int length = vasprintf(&message, format, args);
    va_end(args);
    if (length >= 0) {
        write_log_message(output_fd, message, length);
        free(message);
    }
    errno = saved_errno;
}
