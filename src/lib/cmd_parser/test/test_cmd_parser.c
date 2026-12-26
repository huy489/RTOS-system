#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "cmd_parser.h"

static void test_global_commands(void)
{
    gw_parsed_cmd_t cmd;

    assert(cmd_parser_parse("SCAN_BUS\r\n", &cmd));
    assert(cmd.type == GW_CMD_SCAN_BUS);

    assert(cmd_parser_parse("  list_dev  \n", &cmd));
    assert(cmd.type == GW_CMD_LIST_DEV);

    assert(cmd_parser_parse("BUS_RECOVERY", &cmd));
    assert(cmd.type == GW_CMD_BUS_RECOVERY);

    assert(cmd_parser_parse("status", &cmd));
    assert(cmd.type == GW_CMD_STATUS);

    assert(cmd_parser_parse("REMOVE_DEV 0002\r\n", &cmd));
    assert(cmd.type == GW_CMD_REMOVE_DEV && cmd.did == 0x0002U);

    assert(cmd_parser_parse("INIT_DEV 20 1A86 0001", &cmd));
    assert(cmd.type == GW_CMD_INIT_DEV);
    assert(cmd.i2c_addr == 0x20U && cmd.vid == 0x1A86U && cmd.did == 0x0001U);
    assert(cmd.work_mode == CMD_MODE_ANSWER && cmd.rx_gain == 4U && !cmd.buzzer_enabled);

    assert(cmd_parser_parse("init_dev 0x21 1a86 0002 active 6 on\r\n", &cmd));
    assert(cmd.type == GW_CMD_INIT_DEV);
    assert(cmd.i2c_addr == 0x21U && cmd.vid == 0x1A86U && cmd.did == 0x0002U);
    assert(cmd.work_mode == CMD_MODE_ACTIVE && cmd.rx_gain == 6U && cmd.buzzer_enabled);
}

static void test_node_commands(void)
{
    gw_parsed_cmd_t cmd;

    assert(cmd_parser_parse("0001:PING", &cmd));
    assert(cmd.type == GW_CMD_PING && cmd.did == 0x0001U);

    assert(cmd_parser_parse("0002:get_cfg\r\n", &cmd));
    assert(cmd.type == GW_CMD_GET_CFG && cmd.did == 0x0002U);

    assert(cmd_parser_parse("0001:MODE ACTIVE", &cmd));
    assert(cmd.type == GW_CMD_SET_MODE && cmd.did == 0x0001U && cmd.work_mode == CMD_MODE_ACTIVE);

    assert(cmd_parser_parse("0001:mode answer", &cmd));
    assert(cmd.type == GW_CMD_SET_MODE && cmd.work_mode == CMD_MODE_ANSWER);

    assert(cmd_parser_parse("0001:BUZZER ON", &cmd));
    assert(cmd.type == GW_CMD_SET_BUZZER && cmd.buzzer_enabled);

    assert(cmd_parser_parse("0001:buzzer off", &cmd));
    assert(cmd.type == GW_CMD_SET_BUZZER && !cmd.buzzer_enabled);

    assert(cmd_parser_parse("0001:GAIN 7", &cmd));
    assert(cmd.type == GW_CMD_SET_GAIN && cmd.rx_gain == 7U);

    assert(cmd_parser_parse("0001:FILTER 0", &cmd));
    assert(cmd.type == GW_CMD_SET_FILTER && cmd.did == 0x0001U && cmd.filter_sec == 0U);

    assert(cmd_parser_parse("0002:filter 300", &cmd));
    assert(cmd.type == GW_CMD_SET_FILTER && cmd.did == 0x0002U && cmd.filter_sec == 300U);

    assert(cmd_parser_parse("0001:INV START", &cmd));
    assert(cmd.type == GW_CMD_INV_START);

    assert(cmd_parser_parse("0001:inv stop", &cmd));
    assert(cmd.type == GW_CMD_INV_STOP);

    assert(cmd_parser_parse("0002:READ_UID\n", &cmd));
    assert(cmd.type == GW_CMD_READ_UID && cmd.did == 0x0002U);

    assert(cmd_parser_parse("0001:READ 63", &cmd));
    assert(cmd.type == GW_CMD_READ_BLK && cmd.block_addr == 63U);

    assert(cmd_parser_parse("0001:WRITE 4 HELLO_NODE1\r\n", &cmd));
    assert(cmd.type == GW_CMD_WRITE_BLK && cmd.block_addr == 4U && cmd.write_len == 11U);
    assert(memcmp(cmd.write_data, "HELLO_NODE1\0\0\0\0\0", 16U) == 0);

    assert(cmd_parser_parse("0001:WRITE 4 1234567890ABCDEF", &cmd));
    assert(cmd.type == GW_CMD_WRITE_BLK && cmd.write_len == 16U);
    assert(memcmp(cmd.write_data, "1234567890ABCDEF", 16U) == 0);
}

static void test_invalid_inputs(void)
{
    gw_parsed_cmd_t cmd;

    assert(!cmd_parser_parse(NULL, &cmd));
    assert(!cmd_parser_parse("", &cmd));
    assert(!cmd_parser_parse("   \r\n", &cmd));
    assert(!cmd_parser_parse("BAD_CMD", &cmd));
    assert(!cmd_parser_parse("LIST_DEV EXTRA", &cmd));
    assert(!cmd_parser_parse("SCAN_BUS 1", &cmd));
    assert(!cmd_parser_parse("INIT_DEV 20 1A86", &cmd));          /* missing did */
    assert(!cmd_parser_parse("INIT_DEV 07 1A86 0001", &cmd));     /* addr < 0x08 */
    assert(!cmd_parser_parse("INIT_DEV 78 1A86 0001", &cmd));     /* addr > 0x77 */
    assert(!cmd_parser_parse("INIT_DEV 20 GGGG 0001", &cmd));     /* bad hex */
    assert(!cmd_parser_parse("INIT_DEV 20 1A86 0001 FAST", &cmd));
    assert(!cmd_parser_parse("INIT_DEV 20 1A86 0001 ACTIVE 8", &cmd));
    assert(!cmd_parser_parse("INIT_DEV 20 1A86 0001 ACTIVE 4 ON EXTRA", &cmd));
    assert(!cmd_parser_parse("REMOVE_DEV", &cmd));
    assert(!cmd_parser_parse("REMOVE_DEV 12345", &cmd));
    assert(!cmd_parser_parse("0001:", &cmd));
    assert(!cmd_parser_parse("ZZZZ:PING", &cmd));
    assert(!cmd_parser_parse("0001:PING 1", &cmd));
    assert(!cmd_parser_parse("0001:MODE AUTO", &cmd));
    assert(!cmd_parser_parse("0001:BUZZER 1", &cmd));
    assert(!cmd_parser_parse("0001:GAIN 8", &cmd));
    assert(!cmd_parser_parse("0001:GAIN -1", &cmd));
    assert(!cmd_parser_parse("0001:FILTER", &cmd));
    assert(!cmd_parser_parse("0001:FILTER -1", &cmd));
    assert(!cmd_parser_parse("0001:FILTER 301", &cmd));
    assert(!cmd_parser_parse("0001:INV PAUSE", &cmd));
    assert(!cmd_parser_parse("0001:READ 64", &cmd));
    assert(!cmd_parser_parse("0001:READ", &cmd));
    assert(!cmd_parser_parse("0001:WRITE 4", &cmd));
    assert(!cmd_parser_parse("0001:WRITE 4 12345678901234567", &cmd)); /* 17 bytes */
    assert(!cmd_parser_parse("0001:WRITE 4 A B", &cmd));               /* extra token */
    assert(!cmd_parser_parse("0001:A:B", &cmd));
    assert(!cmd_parser_parse("0001:UNKNOWN", &cmd));
}

int main(void)
{
    test_global_commands();
    test_node_commands();
    test_invalid_inputs();
    printf("[PASS] test_cmd_parser (all cases passed)\n");
    return 0;
}
