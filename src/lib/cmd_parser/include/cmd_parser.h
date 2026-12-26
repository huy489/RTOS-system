#ifndef CMD_PARSER_H
#define CMD_PARSER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CMD_MODE_ANSWER  0U
#define CMD_MODE_ACTIVE  1U

typedef enum {
    GW_CMD_INVALID = 0,
    GW_CMD_SCAN_BUS,
    GW_CMD_LIST_DEV,
    GW_CMD_INIT_DEV,
    GW_CMD_REMOVE_DEV,
    GW_CMD_BUS_RECOVERY,
    GW_CMD_STATUS,
    GW_CMD_PING,
    GW_CMD_GET_CFG,
    GW_CMD_SET_MODE,
    GW_CMD_SET_BUZZER,
    GW_CMD_SET_GAIN,
    GW_CMD_SET_FILTER,
    GW_CMD_INV_START,
    GW_CMD_INV_STOP,
    GW_CMD_READ_UID,
    GW_CMD_READ_BLK,
    GW_CMD_WRITE_BLK,
} gw_cmd_type_t;

typedef struct {
    gw_cmd_type_t type;
    uint16_t did;
    uint16_t vid;
    uint8_t i2c_addr;
    uint8_t work_mode;       /* CMD_MODE_ANSWER (0) / CMD_MODE_ACTIVE (1) */
    uint8_t rx_gain;         /* 0..7 */
    bool buzzer_enabled;
    uint16_t filter_sec;     /* 0 = continuous Active Stream, 1..300 = fixed cooldown (s) */
    uint8_t block_addr;      /* 0..63 */
    uint8_t write_data[16];  /* Zero-padded to 16 bytes */
    uint8_t write_len;       /* Original input byte count (1..16) */
} gw_parsed_cmd_t;

/**
 * @brief Parse a single ASCII command line (case-insensitive, trims CR/LF/spaces).
 *
 * @param line     Null-terminated ASCII command string.
 * @param out_cmd  Output parsed command structure (zeroed on failure).
 * @return true if valid command parsed, false otherwise (caller returns ERR:INVALID_CMD).
 */
bool cmd_parser_parse(const char *line, gw_parsed_cmd_t *out_cmd);

#ifdef __cplusplus
}
#endif

#endif /* CMD_PARSER_H */
