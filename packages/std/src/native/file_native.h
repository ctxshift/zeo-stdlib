#ifndef ZSTD_FILE_NATIVE_H
#define ZSTD_FILE_NATIVE_H

#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
typedef HANDLE FileHandle;
#else
#include <stdio.h>
typedef FILE *FileHandle;
#endif

enum { ZSTD_FILE_READ, ZSTD_FILE_WRITE, ZSTD_FILE_APPEND, ZSTD_FILE_READ_WRITE };

typedef struct { FileHandle handle; int32_t code; } NativeOpen;
typedef struct { uintptr_t count; int32_t code; int32_t eof; } NativeIo;

NativeOpen zstd_file_open(const uint8_t *path, uintptr_t length, int32_t mode);
NativeIo zstd_file_read(FileHandle file, uint8_t *target, uintptr_t offset, uintptr_t length);
NativeIo zstd_file_write(FileHandle file, const uint8_t *source, uintptr_t length, int32_t append);
int32_t zstd_file_close(FileHandle file);

#endif
