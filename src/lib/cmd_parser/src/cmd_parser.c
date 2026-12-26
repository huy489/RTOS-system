#include <ctype.h>
#include <string.h>
#include "cmd_parser.h"

#define CMD_LINE_BUF_SIZE 160U

static bool is_ws(char c)
{
    return (c == ' ' || c == '\t' || c == '\r' || c == '\n');
}

static bool str_eq_ci(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return false;
        }
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0');
}

static char *next_token(char **cursor)
{
    char *p = *cursor;
    while (*p != '\0' && is_ws(*p)) {
        p++;
    }
    if (*p == '\0') {
        *cursor = p;
        return NULL;
    }
    char *start = p;
    while (*p != '\0' && !is_ws(*p)) {
        p++;
    }
    if (*p != '\0') {
        *p = '\0';
        p++;
    }
    *cursor = p;
    return start;
}

static bool parse_hex_u16(const char *tok, uint16_t *out_val)
{
    if (tok == NULL || tok[0] == '\0') {
        return false;
    }
    const char *p = tok;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p += 2;
    }
    size_t digits = 0U;
    uint32_t val = 0U;
    while (*p != '\0') {
        char c = *p++;
        uint32_t d = 0U;
        if (c >= '0' && c <= '9') {
            d = (uint32_t)(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            d = (uint32_t)(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            d = (uint32_t)(c - 'A' + 10);
        } else {
            return false;
        }
        digits++;
        if (digits > 4U) {
            return false;
        }
        val = (val << 4) | d;
    }
    if (digits == 0U || val > 0xFFFFU) {
        return false;
    }
    *out_val = (uint16_t)val;
    return true;
}

static bool parse_hex_addr(const char *tok, uint8_t *out_addr)
{
    uint16_t val = 0U;
    if (!parse_hex_u16(tok, &val)) {
        return false;
    }
    if (val < 0x08U || val > 0x77U) {
        return false;
    }
    *out_addr = (uint8_t)val;
    return true;
}

static bool parse_dec_u8_range(const char *tok, uint8_t min_v, uint8_t max_v, uint8_t *out_val)
{
    if (tok == NULL || tok[0] == '\0') {
        return false;
    }
    uint32_t val = 0U;
    const char *p = tok;
    while (*p != '\0') {
        if (*p < '0' || *p > '9') {
            return false;
        }
        val = val * 10U + (uint32_t)(*p - '0');
        if (val > 255U) {
            return false;
        }
        p++;
    }
    if (val < min_v || val > max_v) {
        return false;
    }
    *out_val = (uint8_t)val;
    return true;
}

static bool parse_dec_u16_range(const char *tok, uint16_t min_v, uint16_t max_v, uint16_t *out_val)
{
    if (tok == NULL || tok[0] == '\0') {
        return false;
    }
    uint32_t val = 0U;
    const char *p = tok;
    while (*p != '\0') {
        if (*p < '0' || *p > '9') {
            return false;
        }
        val = val * 10U + (uint32_t)(*p - '0');
        if (val > 65535U) {
            return false;
        }
        p++;
    }
    if (val < min_v || val > max_v) {
        return false;
    }
    *out_val = (uint16_t)val;
    return true;
}

static bool parse_mode(const char *tok, uint8_t *out_mode)
{
    if (str_eq_ci(tok, "ANSWER")) {
        *out_mode = CMD_MODE_ANSWER;
        return true;
    }
    if (str_eq_ci(tok, "ACTIVE")) {
        *out_mode = CMD_MODE_ACTIVE;
        return true;
    }
    return false;
}

static bool parse_buzzer(const char *tok, bool *out_on)
{
    if (str_eq_ci(tok, "ON")) {
        *out_on = true;
        return true;
    }
    if (str_eq_ci(tok, "OFF")) {
        *out_on = false;
        return true;
    }
    return false;
}

bool cmd_parser_parse(const char *line, gw_parsed_cmd_t *out_cmd)
{
    if (line == NULL || out_cmd == NULL) {
        return false;
    }
    memset(out_cmd, 0, sizeof(*out_cmd));
    out_cmd->type = GW_CMD_INVALID;

    /* Copy into local mutable buffer while checking length */
    size_t raw_len = strlen(line);
    if (raw_len == 0U || raw_len >= CMD_LINE_BUF_SIZE) {
        return false;
    }
    char buf[CMD_LINE_BUF_SIZE];
    memcpy(buf, line, raw_len + 1U);

    char *cursor = buf;
    char *tok0 = next_token(&cursor);
    if (tok0 == NULL) {
        return false;
    }

    /* Check for <DID>:<CMD> form */
    char *colon = strchr(tok0, ':');
    if (colon != NULL) {
        *colon = '\0';
        const char *did_str = tok0;
        const char *cmd_str = colon + 1;
        if (strchr(cmd_str, ':') != NULL || cmd_str[0] == '\0') {
            return false;
        }
        uint16_t did = 0U;
        if (!parse_hex_u16(did_str, &did)) {
            return false;
        }
        out_cmd->did = did;

        if (str_eq_ci(cmd_str, "PING")) {
            if (next_token(&cursor) != NULL) {
                return false;
            }
            out_cmd->type = GW_CMD_PING;
            return true;
        }
        if (str_eq_ci(cmd_str, "GET_CFG")) {
            if (next_token(&cursor) != NULL) {
                return false;
            }
            out_cmd->type = GW_CMD_GET_CFG;
            return true;
        }
        if (str_eq_ci(cmd_str, "READ_UID")) {
            if (next_token(&cursor) != NULL) {
                return false;
            }
            out_cmd->type = GW_CMD_READ_UID;
            return true;
        }
        if (str_eq_ci(cmd_str, "MODE")) {
            char *arg = next_token(&cursor);
            if (arg == NULL || next_token(&cursor) != NULL || !parse_mode(arg, &out_cmd->work_mode)) {
                return false;
            }
            out_cmd->type = GW_CMD_SET_MODE;
            return true;
        }
        if (str_eq_ci(cmd_str, "BUZZER")) {
            char *arg = next_token(&cursor);
            if (arg == NULL || next_token(&cursor) != NULL || !parse_buzzer(arg, &out_cmd->buzzer_enabled)) {
                return false;
            }
            out_cmd->type = GW_CMD_SET_BUZZER;
            return true;
        }
        if (str_eq_ci(cmd_str, "GAIN")) {
            char *arg = next_token(&cursor);
            if (arg == NULL || next_token(&cursor) != NULL ||
                !parse_dec_u8_range(arg, 0U, 7U, &out_cmd->rx_gain)) {
                return false;
            }
            out_cmd->type = GW_CMD_SET_GAIN;
            return true;
        }
        if (str_eq_ci(cmd_str, "FILTER")) {
            char *arg = next_token(&cursor);
            if (arg == NULL || next_token(&cursor) != NULL ||
                !parse_dec_u16_range(arg, 0U, 300U, &out_cmd->filter_sec)) {
                return false;
            }
            out_cmd->type = GW_CMD_SET_FILTER;
            return true;
        }
        if (str_eq_ci(cmd_str, "INV")) {
            char *arg = next_token(&cursor);
            if (arg == NULL || next_token(&cursor) != NULL) {
                return false;
            }
            if (str_eq_ci(arg, "START")) {
                out_cmd->type = GW_CMD_INV_START;
                return true;
            }
            if (str_eq_ci(arg, "STOP")) {
                out_cmd->type = GW_CMD_INV_STOP;
                return true;
            }
            return false;
        }
        if (str_eq_ci(cmd_str, "READ")) {
            char *arg = next_token(&cursor);
            if (arg == NULL || next_token(&cursor) != NULL ||
                !parse_dec_u8_range(arg, 0U, 63U, &out_cmd->block_addr)) {
                return false;
            }
            out_cmd->type = GW_CMD_READ_BLK;
            return true;
        }
        if (str_eq_ci(cmd_str, "WRITE")) {
            char *blk_arg = next_token(&cursor);
            char *data_arg = next_token(&cursor);
            if (blk_arg == NULL || data_arg == NULL || next_token(&cursor) != NULL) {
                return false;
            }
            if (!parse_dec_u8_range(blk_arg, 0U, 63U, &out_cmd->block_addr)) {
                return false;
            }
            size_t dlen = strlen(data_arg);
            if (dlen == 0U || dlen > 16U) {
                return false;
            }
            for (size_t i = 0U; i < dlen; i++) {
                unsigned char ch = (unsigned char)data_arg[i];
                if (ch < 0x21U || ch > 0x7EU) {
                    return false;
                }
            }
            memcpy(out_cmd->write_data, data_arg, dlen);
            out_cmd->write_len = (uint8_t)dlen;
            out_cmd->type = GW_CMD_WRITE_BLK;
            return true;
        }
        memset(out_cmd, 0, sizeof(*out_cmd));
        return false;
    }

    /* Global / Admin commands */
    if (str_eq_ci(tok0, "SCAN_BUS")) {
        if (next_token(&cursor) != NULL) {
            return false;
        }
        out_cmd->type = GW_CMD_SCAN_BUS;
        return true;
    }
    if (str_eq_ci(tok0, "LIST_DEV")) {
        if (next_token(&cursor) != NULL) {
            return false;
        }
        out_cmd->type = GW_CMD_LIST_DEV;
        return true;
    }
    if (str_eq_ci(tok0, "BUS_RECOVERY")) {
        if (next_token(&cursor) != NULL) {
            return false;
        }
        out_cmd->type = GW_CMD_BUS_RECOVERY;
        return true;
    }
    if (str_eq_ci(tok0, "STATUS")) {
        if (next_token(&cursor) != NULL) {
            return false;
        }
        out_cmd->type = GW_CMD_STATUS;
        return true;
    }
    if (str_eq_ci(tok0, "REMOVE_DEV")) {
        char *did_tok = next_token(&cursor);
        if (did_tok == NULL || next_token(&cursor) != NULL ||
            !parse_hex_u16(did_tok, &out_cmd->did)) {
            return false;
        }
        out_cmd->type = GW_CMD_REMOVE_DEV;
        return true;
    }
    if (str_eq_ci(tok0, "INIT_DEV")) {
        char *addr_tok = next_token(&cursor);
        char *vid_tok = next_token(&cursor);
        char *did_tok = next_token(&cursor);
        if (addr_tok == NULL || vid_tok == NULL || did_tok == NULL) {
            return false;
        }
        if (!parse_hex_addr(addr_tok, &out_cmd->i2c_addr) ||
            !parse_hex_u16(vid_tok, &out_cmd->vid) ||
            !parse_hex_u16(did_tok, &out_cmd->did)) {
            memset(out_cmd, 0, sizeof(*out_cmd));
            return false;
        }
        /* Optional defaults */
        out_cmd->work_mode = CMD_MODE_ANSWER;
        out_cmd->rx_gain = 4U;
        out_cmd->buzzer_enabled = false;

        char *mode_tok = next_token(&cursor);
        if (mode_tok != NULL) {
            if (!parse_mode(mode_tok, &out_cmd->work_mode)) {
                memset(out_cmd, 0, sizeof(*out_cmd));
                return false;
            }
            char *gain_tok = next_token(&cursor);
            if (gain_tok != NULL) {
                if (!parse_dec_u8_range(gain_tok, 0U, 7U, &out_cmd->rx_gain)) {
                    memset(out_cmd, 0, sizeof(*out_cmd));
                    return false;
                }
                char *buzz_tok = next_token(&cursor);
                if (buzz_tok != NULL) {
                    if (!parse_buzzer(buzz_tok, &out_cmd->buzzer_enabled) ||
                        next_token(&cursor) != NULL) {
                        memset(out_cmd, 0, sizeof(*out_cmd));
                        return false;
                    }
                }
            }
        }
        out_cmd->type = GW_CMD_INIT_DEV;
        return true;
    }

    return false;
}
