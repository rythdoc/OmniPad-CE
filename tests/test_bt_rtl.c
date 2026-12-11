/* Realtek firmware patch selection (src/bt_rtl.c), the same steps that loaded the RTL8761BU on the PC */
#include "bt_rtl.h"

#include <stdio.h>
#include <string.h>

static int failures, checks;

#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }

/* Two patches (chip ids 1 and 2), then the extension section with project id 14 */
static size_t make_fw(uint8_t *fw)
{
    memset(fw, 0, 256);
    memcpy(fw, "Realtech", 8);
    put32(fw + 8, 0x11223344);
    put16(fw + 12, 2);
    put16(fw + 14, 1); put16(fw + 16, 2);          /* chip ids */
    put16(fw + 18, 8); put16(fw + 20, 12);         /* lengths */
    put32(fw + 22, 30); put32(fw + 26, 38);        /* offsets */
    for (int i = 0; i < 8; i++) fw[30 + i] = (uint8_t)(0xA0 + i);
    for (int i = 0; i < 12; i++) fw[38 + i] = (uint8_t)(0xB0 + i);
    size_t n = 50;
    fw[n++] = 14; fw[n++] = 1; fw[n++] = 0;        /* data, length, opcode (read backwards) */
    fw[n++] = 0x51; fw[n++] = 0x04; fw[n++] = 0xfd; fw[n++] = 0x77;
    return n;
}

static void test_synthetic(void)
{
    uint8_t fw[256], out[256];
    const uint8_t cfg[3] = { 0x55, 0xab, 0x23 };
    size_t len = make_fw(fw);
    rtl_fw_info_t info;

    int n = rtl_fw_build(fw, len, cfg, sizeof(cfg), 1, out, sizeof(out), &info);
    CHECK(n == 12 + 3, "ROM 1 picks the 12-byte patch plus config, got %d", n);
    CHECK(info.patch_index == 1 && info.project_id == 14, "patch %d project %d", info.patch_index, info.project_id);
    CHECK(out[0] == 0xB0 && out[7] == 0xB7, "patch bytes copied");
    CHECK(out[8] == 0x44 && out[11] == 0x11, "last word replaced by the firmware version");
    CHECK(out[12] == 0x55 && out[14] == 0x23, "config appended");

    n = rtl_fw_build(fw, len, NULL, 0, 0, out, sizeof(out), &info);
    CHECK(n == 8 && info.patch_index == 0, "ROM 0 picks the first patch, got %d", n);
    CHECK(rtl_fw_build(fw, len, NULL, 0, 5, out, sizeof(out), &info) == -2, "no patch for ROM 5");
    CHECK(rtl_fw_build(fw, len, NULL, 0, 1, out, 10, &info) == -3, "output too small");

    fw[0] = 'X';
    CHECK(rtl_fw_build(fw, len, NULL, 0, 1, out, sizeof(out), &info) == -1, "bad signature");
    fw[0] = 'R';
    put16(fw + 20, 200);
    CHECK(rtl_fw_build(fw, len, NULL, 0, 1, out, sizeof(out), &info) == -1, "patch past end of file");
}

static void test_ids(void)
{
    CHECK(rtl_expected_project(0x8761, 0x000b) == 14, "RTL8761B");
    CHECK(rtl_expected_project(0x8761, 0x000a) == 3, "RTL8761A");
    CHECK(rtl_expected_project(0x8821, 0x000c) == 10, "RTL8821CU");
    CHECK(rtl_expected_project(0x8822, 0x000b) == -1, "no embedded firmware for RTL8822BU");
    CHECK(rtl_expected_project(0xdead, 0xbeef) == -1, "unknown chip");
    CHECK(rtl_fragment_index(0, 3) == 0x00, "first fragment");
    CHECK(rtl_fragment_index(2, 3) == 0x82, "last fragment flagged");
    CHECK(rtl_fragment_index(0x80, 200) == 0x01, "index wraps after 0x7f");
}

/* Which embedded blob a factory ROM gets, and which chips are left alone (Archer T2UB Nano rev 1) */
static void test_rom_selection(void)
{
    CHECK(rtl_rom_chip(0x8761, 0x000b) == RTL_CHIP_8761BU, "UB500 ROM gets RTL8761BU firmware");
    CHECK(rtl_rom_chip(0x8821, 0x000c) == RTL_CHIP_8821CU, "Archer T2UB Nano ROM gets RTL8821CU firmware");
    CHECK(strcmp(rtl_chip_name(RTL_CHIP_8821CU), "RTL8821CU") == 0, "8821CU name");
    CHECK(strcmp(rtl_chip_name(RTL_CHIP_8761BU), "RTL8761BU") == 0, "8761BU name");
    CHECK(strcmp(rtl_chip_name(RTL_CHIP_NONE), "unknown") == 0, "unnamed chip");

    /* Other Realtek USB ROMs are recognised, but this build has no firmware for them */
    CHECK(rtl_rom_chip(0x8761, 0x000a) == RTL_CHIP_NONE && rtl_is_usb_rom(0x8761, 0x000a), "RTL8761AU unsupported");
    CHECK(rtl_rom_chip(0x8821, 0x000a) == RTL_CHIP_NONE && rtl_is_usb_rom(0x8821, 0x000a), "RTL8821AU unsupported");
    CHECK(rtl_rom_chip(0x8822, 0x000c) == RTL_CHIP_NONE && rtl_is_usb_rom(0x8822, 0x000c), "RTL8822CU unsupported");
    CHECK(rtl_is_usb_rom(0x8821, 0x000c) && rtl_is_usb_rom(0x8761, 0x000b), "supported chips are ROMs too");

    /* A patched chip reports its firmware's version, not a ROM tuple: never re-patch it */
    CHECK(rtl_rom_chip(0x8761, 0xdfc6) == RTL_CHIP_NONE && !rtl_is_usb_rom(0x8761, 0xdfc6), "patched 8761BU");
    CHECK(rtl_rom_chip(0x8821, 0x75b8) == RTL_CHIP_NONE && !rtl_is_usb_rom(0x8821, 0x75b8), "patched 8821CU");
    CHECK(rtl_rom_chip(0x7b7b, 0x7b7b) == RTL_CHIP_NONE && !rtl_is_usb_rom(0x7b7b, 0x7b7b), "patched marker");
}

/* The linux-firmware files, when tools/get-bt-firmware.sh has fetched them */
static void test_real_file(rtl_chip_t chip, const char *stem)
{
    static uint8_t fw[64 * 1024], cfg[64], out[64 * 1024];
    char path[128];
    snprintf(path, sizeof(path), "firmware/rtl_bt/%s_fw.bin", stem);
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("skip: %s not present\n", path);
        return;
    }
    size_t len = fread(fw, 1, sizeof(fw), f);
    fclose(f);
    size_t cfg_len = 0;
    snprintf(path, sizeof(path), "firmware/rtl_bt/%s_config.bin", stem);
    f = fopen(path, "rb");
    if (f) { cfg_len = fread(cfg, 1, sizeof(cfg), f); fclose(f); }

    uint16_t lmp_sub = chip == RTL_CHIP_8821CU ? 0x8821 : 0x8761;
    uint16_t hci_rev = chip == RTL_CHIP_8821CU ? 0x000c : 0x000b;
    int want = rtl_expected_project(lmp_sub, hci_rev);
    int built = 0;
    for (int rom = 0; rom < 8; rom++) {
        rtl_fw_info_t info;
        int n = rtl_fw_build(fw, len, cfg, cfg_len, (uint8_t)rom, out, sizeof(out), &info);
        if (n < 0) continue;
        built++;
        CHECK(info.project_id == want, "%s real file project %d, expected %d", stem, info.project_id, want);
        CHECK(n == info.patch_len + (int)cfg_len, "%s length adds up", stem);
        printf("real file %s: ROM %d -> patch %d, %d bytes, %d fragments\n", stem, rom, info.patch_index, n,
               (n + RTL_FRAGMENT_LEN - 1) / RTL_FRAGMENT_LEN);
    }
    CHECK(built > 0, "%s real file has a patch for some ROM", stem);
}

int main(void)
{
    test_synthetic();
    test_ids();
    test_rom_selection();
    test_real_file(RTL_CHIP_8761BU, "rtl8761bu");
    test_real_file(RTL_CHIP_8821CU, "rtl8821c");
    printf("test_bt_rtl: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
