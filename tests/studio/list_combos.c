/*
 * Copyright (c) 2026 cormoran
 *
 * SPDX-License-Identifier: MIT
 */

#include <errno.h>
#include <string.h>
#include <pb_encode.h>
#include <pb_decode.h>
#include <zephyr/init.h>
#include <zmk/studio/custom.h>
#include <cormoran/runtime_combo/runtime_combo.h>
#include <cormoran/runtime_combo/runtime_combo.pb.h>
#include <cormoran/zmk/custom_settings.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

BUILD_ASSERT(sizeof(cormoran_runtime_combo_Response) <= 256, "Keep the RPC buffer bounded");

#define TEST_CHECK(expr)                                                                           \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            LOG_ERR("ListCombos failed at line %d: %s", __LINE__, #expr);                          \
            return -EINVAL;                                                                        \
        }                                                                                          \
    } while (0)

static bool request_list(zmk_custom_CallResponse *response) {
    const zmk_custom_CallRequest request = {.payload = {.size = 2, .bytes = {0x0a, 0}}};
    STRUCT_SECTION_FOREACH(zmk_rpc_custom_subsystem, subsystem) {
        if (strcmp(subsystem->identifier, ZMK_RUNTIME_COMBO_SUBSYSTEM_ID) == 0) {
            return subsystem->handler(&request, &response->payload);
        }
    }
    return false;
}

static int test_list_combos(void) {
    const struct zmk_custom_setting *bodies =
        zmk_custom_setting_find_array(ZMK_RUNTIME_COMBO_SUBSYSTEM_ID, ZMK_RUNTIME_COMBO_COMBOS_KEY);
    const struct zmk_custom_setting *names =
        zmk_custom_setting_find_array(ZMK_RUNTIME_COMBO_SUBSYSTEM_ID, ZMK_RUNTIME_COMBO_NAMES_KEY);
    const uint32_t count = zmk_runtime_combo_max_count();
    const struct zmk_custom_setting *last = zmk_custom_setting_find_array_element(
        ZMK_RUNTIME_COMBO_SUBSYSTEM_ID, ZMK_RUNTIME_COMBO_COMBOS_KEY, count - 1);
    const enum zmk_custom_setting_write_mode memory = ZMK_CUSTOM_SETTING_WRITE_MODE_MEMORY;
    zmk_custom_CallResponse response = zmk_custom_CallResponse_init_zero;
    static uint8_t wire[512];
    TEST_CHECK(bodies && names && last);
    TEST_CHECK(request_list(&response));
    pb_ostream_t out = pb_ostream_from_buffer(wire, sizeof(wire));
    TEST_CHECK(pb_encode(&out, zmk_custom_CallResponse_fields, &response));
    /* CallResponse.payload wraps Response.list_combos with an empty list. */
    const uint8_t empty[] = {0x12, 2, 0x12, 0};
    TEST_CHECK(out.bytes_written == sizeof(empty) && memcmp(empty, wire, sizeof(empty)) == 0);

    /* Even an empty, addressable slot has a present BehaviorBinding. Match
     * the original wire format beyond the former 16-element C array. */
    const struct zmk_custom_setting_value blank = {.type = ZMK_CUSTOM_SETTING_VALUE_TYPE_BYTES};
    TEST_CHECK(zmk_custom_setting_write_array_element(last, &blank, count, memory) == 0);
    TEST_CHECK(request_list(&response));
    size_t size;
    TEST_CHECK(pb_get_encoded_size(&size, zmk_custom_CallResponse_fields, &response));
    for (int pass = 0; pass < 2; pass++) {
        out = pb_ostream_from_buffer(wire, sizeof(wire));
        TEST_CHECK(pb_encode(&out, zmk_custom_CallResponse_fields, &response));
        TEST_CHECK(out.bytes_written == size);
        pb_istream_t input = pb_istream_from_buffer(wire, size);
        uint32_t length;
        for (int depth = 0; depth < 2; depth++) {
            uint8_t tag;
            TEST_CHECK(pb_read(&input, &tag, 1) && tag == 0x12);
            TEST_CHECK(pb_decode_varint32(&input, &length) && length == input.bytes_left);
        }
        const uint8_t first[] = {0x0a, 2, 0x22, 0};
        const uint8_t *entry = wire + size - input.bytes_left;
        TEST_CHECK(input.bytes_left == sizeof(first) + (count - 1) * 6);
        TEST_CHECK(memcmp(entry, first, sizeof(first)) == 0);
        entry += sizeof(first);
        for (uint8_t i = 1; i < count; i++) {
            const uint8_t expected[] = {0x0a, 4, 0x08, i, 0x22, 0};
            TEST_CHECK(memcmp(entry, expected, sizeof(expected)) == 0);
            entry += sizeof(expected);
        }
    }
    TEST_CHECK(zmk_runtime_combo_write_name(0, "changed", false) == 0);
    out = pb_ostream_from_buffer(wire, sizeof(wire));
    TEST_CHECK(!pb_encode(&out, zmk_custom_CallResponse_fields, &response));
    TEST_CHECK(request_list(&response));
    out = pb_ostream_from_buffer(wire, sizeof(wire));
    TEST_CHECK(pb_encode(&out, zmk_custom_CallResponse_fields, &response));
    TEST_CHECK(out.bytes_written == size + 9);

    /* Iterating through all slots may evict the original element view. */
    last = zmk_custom_setting_find_array_element(ZMK_RUNTIME_COMBO_SUBSYSTEM_ID,
                                                 ZMK_RUNTIME_COMBO_COMBOS_KEY, count - 1);
    /* Invalid storage still produces a complete Response.error. */
    TEST_CHECK(zmk_custom_setting_write_array_element(last, &ZMK_CUSTOM_SETTING_VALUE_BYTES(0xff),
                                                      count, memory) == 0);
    TEST_CHECK(request_list(&response));
    out = pb_ostream_from_buffer(wire, sizeof(wire));
    TEST_CHECK(pb_encode(&out, zmk_custom_CallResponse_fields, &response));
    TEST_CHECK(out.bytes_written > 2 && wire[2] == 0x0a);

    TEST_CHECK(zmk_custom_setting_discard(bodies) == 0);
    TEST_CHECK(zmk_custom_setting_discard(names) == 0);
    LOG_INF("PASS: ListCombos empty, %u slots, stale revision, invalid record", count);
    return 0;
}

SYS_INIT(test_list_combos, APPLICATION, 99);
