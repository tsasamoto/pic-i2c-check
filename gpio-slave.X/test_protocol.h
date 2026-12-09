#ifndef TEST_PROTOCOL_H
#define TEST_PROTOCOL_H

#define TEST_ADDRESS             0x2CU
#define TEST_WRITE_DATA          0x10U
#define TEST_SELECT_READ         0x11U
#define TEST_ARM_ADDRESS_NACK    0xE1U
#define TEST_ARM_DATA_NACK       0xE2U
#define TEST_ARM_SCL_TIMEOUT     0xE3U
#define TEST_ARM_SCL_SHORT       0xE4U
#define TEST_ARM_SDA_CLEAR_3     0xE5U
#define TEST_ARM_SDA_CLEAR_9     0xE6U
#define TEST_ARM_SDA_STUCK       0xE7U
#define TEST_ARM_RESTART_CLASH   0xE8U
#define TEST_ARM_SCL_STUCK       0xE9U
#define TEST_ARM_READ_RELEASE    0xEAU
#define TEST_ARM_MIDDLE_NACK     0xEBU
#define TEST_ARM_LAST_NACK       0xECU
#define TEST_ARM_DATA_TIMEOUT    0xEDU
#define TEST_DATA_TIMEOUT_INDEX  1U
#define TEST_WRITE_ECHO_8        0x12U
#define TEST_WRITE_ECHO_15       0x13U
#define TEST_ECHO_8_LENGTH       8U
#define TEST_ECHO_15_LENGTH      15U
#define TEST_DATA_CAPACITY       4U
#define TEST_SCL_HOLD_MS         80U
#define TEST_SCL_STUCK_MS        120U

#endif
