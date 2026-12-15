# MemoryScanner

Android native process-memory reader for authorized debugging and analysis of applications you own or are permitted to test.

## Requirements

- Android device with root access.
- Android NDK r27c or compatible.
- A 64-bit or 32-bit Android ABI supported by the build.

## Build locally

Run from this directory:

```bash
ndk-build
```

The executables are written to:

- `libs/arm64-v8a/memscanner`
- `libs/armeabi-v7a/memscanner`

## Push to a device

For a 64-bit device:

```bash
adb push libs/arm64-v8a/memscanner /data/local/tmp/memscanner
adb shell chmod 755 /data/local/tmp/memscanner
```

Run it against an application process you are authorized to inspect:

```bash
adb shell su -c "/data/local/tmp/memscanner <process_name>"
```

## Features

- Finds a process by its name in `/proc`.
- Reads readable process mappings through `/proc/<pid>/mem`.
- Parses `/proc/<pid>/maps`.
- Searches readable mappings for consecutive finite float values in a configurable numeric range.
- Includes a bounded region-dump helper for authorized debugging.

## Notes

Android SELinux and kernel ptrace restrictions may prevent access even when the binary is run as root. The tool opens target memory read-only; it does not write to the target process.

Use only on your own applications or where you have explicit authorization. Do not use it to access other users' data.
