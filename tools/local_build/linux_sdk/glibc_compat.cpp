// The pinned sysroot hides glibc symbols newer than its compatibility floor, but the
// static libc++ calls copy_file_range (glibc 2.27) from std::filesystem::copy_file.
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

extern "C" ssize_t copy_file_range(int input, off64_t* inputOffset, int output,
                                   off64_t* outputOffset, size_t length, unsigned int flags) {
    return syscall(SYS_copy_file_range, input, inputOffset, output, outputOffset, length, flags);
}
