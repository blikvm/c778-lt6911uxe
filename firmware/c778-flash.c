// SPDX-License-Identifier: GPL-2.0-only
// LT6911UXE 32 KiB firmware-area protocol, adapted from Lontium's GPL
// LT6911UXE Linux Driver v2.0. Transport and full readback are Linux userspace.
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

enum {
    FLASH_SIZE = 32768, PAGE_SIZE = 256, FIFO_SIZE = 32,
    VERSION_OFFSET = 0x1003, CHIP_ADDRESS = 0x2b,
    DIFFERENT = 2, RESET_REQUIRED = 3, RESET_SAME_VERSION = 4, UNREACHABLE = 5,
};
static int bus = -1;
static bool gate_open;
static bool probing;
static const char driver_path[] = "/sys/bus/i2c/devices/10-002b/driver";

static void delay_us(long micros)
{
    struct timespec delay = {micros / 1000000, micros % 1000000 * 1000};
    while (nanosleep(&delay, &delay) && errno == EINTR) {}
}

static int send_register(uint8_t reg, uint8_t value)
{
    const uint8_t message[] = {reg, value};
    const ssize_t sent = write(bus, message, sizeof(message));
    if (sent == sizeof(message))
        return 0;
    if (sent >= 0)
        errno = EIO;
    return -1;
}

static void transfer_error(const char *operation, uint8_t reg)
{
    const int error = errno;
    fprintf(stderr, "%s register 0x%02x: %s\n", operation, reg, strerror(error));
    exit(probing && (error == ENXIO || error == EREMOTEIO) ? UNREACHABLE : EXIT_FAILURE);
}

static void reg_write(uint8_t reg, uint8_t value)
{
    if (send_register(reg, value))
        transfer_error("I2C write", reg);
}

static uint8_t reg_read(uint8_t reg)
{
    uint8_t value;
    struct i2c_msg messages[] = {
        {.addr = CHIP_ADDRESS, .len = 1, .buf = &reg},
        {.addr = CHIP_ADDRESS, .flags = I2C_M_RD, .len = 1, .buf = &value},
    };
    struct i2c_rdwr_ioctl_data transfer = {.msgs = messages, .nmsgs = 2};
    const int result = ioctl(bus, I2C_RDWR, &transfer);
    if (result != 2) {
        if (result >= 0)
            errno = EIO;
        transfer_error("I2C read", reg);
    }
    return value;
}

static void close_device(void)
{
    if (gate_open && (send_register(0xff, 0xe0) || send_register(0xee, 0x00)))
        fprintf(stderr, "Could not close bridge register access\n");
    if (bus >= 0)
        close(bus);
}

static void open_device(uint8_t version[4])
{
    if (!access(driver_path, F_OK)) {
        fprintf(stderr, "Stop capture and release the C778 driver first\n");
        exit(EXIT_FAILURE);
    }
    bus = open("/dev/i2c-10", O_RDWR | O_CLOEXEC);
    if (bus < 0 || ioctl(bus, I2C_SLAVE, CHIP_ADDRESS) < 0) {
        perror("Open CSI0 I2C");
        exit(EXIT_FAILURE);
    }
    atexit(close_device);
    probing = true;
    reg_write(0xff, 0xe0);
    gate_open = true;
    reg_write(0xee, 0x01);
    reg_write(0xff, 0xe1);
    const uint8_t high = reg_read(0x00);
    const uint8_t low = reg_read(0x01);
    probing = false;
    if (high != 0x21 || low != 0x02) {
        fprintf(stderr, "Expected LT6911UXE chip ID 2102, got %02x%02x\n", high, low);
        exit(EXIT_FAILURE);
    }
    reg_write(0xff, 0xe0);
    for (uint8_t i = 0; i < 4; ++i)
        version[i] = reg_read(0x80 + i);
}

static void flash_control(uint8_t operation)
{
    reg_write(0x5a, operation);
    reg_write(0x5a, 0x00);
}

static void flash_address(unsigned address)
{
    reg_write(0x5b, address >> 16);
    reg_write(0x5c, address >> 8);
    reg_write(0x5d, address);
}

static void flash_configure(void)
{
    reg_write(0xff, 0xe0);
    reg_write(0xee, 0x01);
    reg_write(0x5e, 0xc1);
    reg_write(0x58, 0x00);
    reg_write(0x59, 0x50);
    flash_control(0x10);
    reg_write(0x58, 0x21);
}

static void flash_read_chunk(unsigned address, uint8_t bytes[FIFO_SIZE])
{
    reg_write(0x5e, 0x5f);
    flash_control(0x20);
    flash_address(address);
    flash_control(0x10);
    reg_write(0x58, 0x21);
    for (unsigned i = 0; i < FIFO_SIZE; ++i)
        bytes[i] = reg_read(0x5f);
}

static void flash_read(uint8_t image[FLASH_SIZE])
{
    uint8_t priming[FIFO_SIZE];
    flash_configure();
    reg_write(0x55, 0x00);
    reg_write(0x56, 0x03);
    flash_read_chunk(0, priming);
    for (unsigned address = 0; address < FLASH_SIZE; address += FIFO_SIZE)
        flash_read_chunk(address, image + address);
    flash_control(0x08);
}

static void flash_write(const uint8_t image[FLASH_SIZE])
{
    flash_configure();
    flash_control(0x04);
    flash_address(0);
    flash_control(0x01);
    reg_write(0xff, 0xe1);
    reg_write(0x03, 0x3f);
    reg_write(0x03, 0xff);
    reg_write(0xff, 0xe0);
    reg_write(0x5e, 0x40);
    reg_write(0x56, 0x05);
    reg_write(0x55, 0x25);
    reg_write(0x55, 0x01);
    reg_write(0x58, 0x21);
    delay_us(600000);

    for (unsigned page = 0; page < FLASH_SIZE; page += PAGE_SIZE) {
        reg_write(0x55, 0x80);
        reg_write(0x5e, 0xc0);
        reg_write(0x58, 0x21);
        for (unsigned i = 0; i < PAGE_SIZE; ++i)
            reg_write(0x59, image[page + i]);
        flash_control(0x04);
        flash_control(0x30);
        delay_us(200);
    }
    flash_control(0x08);
    delay_us(1000);
}

static bool filled_with(const uint8_t *bytes, size_t length, uint8_t value)
{
    for (size_t i = 0; i < length; ++i)
        if (bytes[i] != value)
            return false;
    return true;
}

static uint8_t flash_crc(const uint8_t image[FLASH_SIZE])
{
    uint8_t crc = 0;
    for (unsigned i = 0; i < FLASH_SIZE - 1; ++i) {
        crc ^= image[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc << 1) ^ ((crc & 0x80) ? 0x31 : 0);
    }
    return crc;
}

static void load_image(const char *path, uint8_t image[FLASH_SIZE])
{
    FILE *file = fopen(path, "rb");
    if (!file) {
        perror(path);
        exit(EXIT_FAILURE);
    }
    memset(image, 0xff, FLASH_SIZE);
    size_t size = fread(image, 1, FLASH_SIZE, file);
    bool unreadable = ferror(file);
    fclose(file);
    if (unreadable || size < VERSION_OFFSET + 4 || size >= FLASH_SIZE ||
        filled_with(image + VERSION_OFFSET, 4, 0xff) ||
        filled_with(image + VERSION_OFFSET, 4, 0)) {
        fprintf(stderr, "Invalid LT6911UXE payload or missing version field: %s\n", path);
        exit(EXIT_FAILURE);
    }
    image[FLASH_SIZE - 1] = flash_crc(image);
}

static void save_backup(const char *path, const uint8_t image[FLASH_SIZE])
{
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) {
        perror(path);
        exit(EXIT_FAILURE);
    }
    size_t written = 0;
    while (written < FLASH_SIZE) {
        ssize_t result = write(fd, image + written, FLASH_SIZE - written);
        if (result < 0 && errno == EINTR)
            continue;
        if (result <= 0) {
            perror("Write Flash backup");
            exit(EXIT_FAILURE);
        }
        written += result;
    }
    if (fsync(fd) || close(fd)) {
        perror("Save Flash backup");
        exit(EXIT_FAILURE);
    }
    printf("Saved original Flash: %s (stored CRC 0x%02x)\n", path, image[FLASH_SIZE - 1]);
}

static void print_version(const char *label, const uint8_t version[4])
{
    printf("%s%02x%02x%02x%02x\n", label, version[0], version[1], version[2], version[3]);
}

int main(int argc, char **argv)
{
    static uint8_t expected[FLASH_SIZE], current[FLASH_SIZE], second_read[FLASH_SIZE];
    uint8_t running[4];
    const bool update = argc == 4 && !strcmp(argv[1], "update");
    const bool runtime = argc == 3 && !strcmp(argv[1], "runtime");
    if (!update && !runtime && !(argc == 3 && !strcmp(argv[1], "check"))) {
        fprintf(stderr, "Usage: %s check|runtime IMAGE.bin | update IMAGE.bin BACKUP.bin\n", argv[0]);
        return EXIT_FAILURE;
    }
    load_image(argv[2], expected);
    open_device(running);
    const uint8_t *target = expected + VERSION_OFFSET;
    const bool running_target = !memcmp(running, target, 4);
    print_version("Running firmware: ", running);
    print_version("Expected firmware: ", target);

    if (runtime)
        return running_target ? EXIT_SUCCESS : RESET_REQUIRED;

    flash_read(current);
    if (!memcmp(current, expected, FLASH_SIZE)) {
        printf("Verified all %d Flash bytes (CRC 0x%02x)\n", FLASH_SIZE, expected[FLASH_SIZE - 1]);
        return running_target ? EXIT_SUCCESS : RESET_REQUIRED;
    }
    printf("Firmware area: %s\n", filled_with(current, FLASH_SIZE, 0xff) ? "blank" : "different image");
    if (!update)
        return DIFFERENT;

    flash_read(second_read);
    if (memcmp(current, second_read, FLASH_SIZE)) {
        fprintf(stderr, "Two Flash reads disagree; erase cancelled\n");
        return EXIT_FAILURE;
    }
    save_backup(argv[3], current);
    puts("Programming C778 Flash; keep the module powered");
    fflush(stdout);

    // Let the erase, write, and verification finish if the operator interrupts.
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);
    sigaddset(&signals, SIGTERM);
    if (sigprocmask(SIG_BLOCK, &signals, NULL)) {
        perror("Protect Flash write");
        return EXIT_FAILURE;
    }
    flash_write(expected);
    flash_read(current);
    if (memcmp(current, expected, FLASH_SIZE)) {
        fprintf(stderr, "Flash verification failed; keep C778 powered. Backup: %s\n", argv[3]);
        return EXIT_FAILURE;
    }
    printf("Verified all %d programmed bytes (CRC 0x%02x); reset C778 to activate\n",
           FLASH_SIZE, expected[FLASH_SIZE - 1]);
    return running_target ? RESET_SAME_VERSION : RESET_REQUIRED;
}
