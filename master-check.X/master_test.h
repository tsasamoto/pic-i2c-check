#ifndef MASTER_TEST_H
#define MASTER_TEST_H

#include <stdint.h>

#define MASTER_TEST_ROUNDS 20000U
#define MASTER_FAILURE_LIMIT 10U

typedef enum
{
    CASE_SINGLE_BYTE,
    CASE_MULTI_BYTE,
    CASE_REPEATED_START,
    CASE_ADDRESS_NACK_WRITE,
    CASE_ADDRESS_NACK_READ,
    CASE_DATA_NACK,
    CASE_SCL_TIMEOUT,
    CASE_COUNT
} TestCase;

typedef enum
{
    TEST_OK,
    TEST_ADDRESS_NACK,
    TEST_DATA_NACK,
    TEST_BUS_COLLISION,
    TEST_TIMEOUT,
    TEST_NOT_STARTED,
    TEST_NO_DATA_MATCH,
    TEST_NOT_RUN = 0xFF
} TransferResult;

typedef enum
{
    TX_NONE, TX_ADDRESS, TX_DATA
} TxPhase;

typedef struct
{
    uint8_t rawError;
    uint8_t txPhase;
    uint8_t state;
    uint8_t sspStat;
    uint8_t sspCon1;
    uint8_t sspCon2;
    uint8_t pir3;
    uint8_t lines;       /* PORTC bits 3 (SCL) and 4 (SDA). */
    uint8_t timer4Flag;
    uint8_t txRemaining;
    uint8_t rxRemaining;
} BusSnapshot;

typedef struct
{
    uint8_t requested;
    uint8_t completed;   /* STOP IRQ received with PEN cleared and P set. */
    uint8_t sspStat;
    uint8_t sspCon2;
    uint8_t lines;       /* PORTC bits 3 (SCL) and 4 (SDA). */
} StopSnapshot;

typedef struct
{
    uint16_t round;
    uint8_t baseline;
    uint8_t arm;
    uint8_t fault;
    uint8_t initialWrite;
    uint8_t initialRead;
    uint8_t rejectedDataCheck;
    uint8_t busClear;
    uint8_t retryWrite;
    uint8_t retryRead;
    uint8_t pass;
    BusSnapshot faultSnapshot;
    StopSnapshot faultStop;
    BusSnapshot firstOtherError;
    uint8_t otherResult;
    uint8_t compareIndex;
    uint8_t expectedByte;
    uint8_t actualByte;
} CaseResult;

typedef struct
{
    uint16_t passes;
    uint16_t failures;
} TestCounts;

typedef enum
{
    STRESS_START_RELEASE, STRESS_START_STOP, STRESS_ADDRESS_PARTIAL,
    STRESS_ADDRESS_ACK, STRESS_DATA_PARTIAL_STOP, STRESS_DATA_PARTIAL_RELEASE,
    STRESS_DATA_ACK, STRESS_SCL_SHORT, STRESS_SDA_CLEAR_3, STRESS_SDA_CLEAR_9,
    STRESS_SDA_STUCK, STRESS_RESTART_CLASH, STRESS_SCL_STUCK,
    STRESS_READ_EARLY_END, STRESS_READ_RELEASE,
    STRESS_MIDDLE_NACK, STRESS_LAST_NACK, STRESS_DATA_ACK_TIMEOUT,
    STRESS_ECHO_8, STRESS_ECHO_15, STRESS_COUNT
} StressCase;

typedef struct
{
    uint16_t round;
    uint8_t pass, baseline, arm, injection, fault, check;
    uint8_t rawError, txPhase, txRemaining, sspStat, sspCon2, lines, timer4Flag, stop;
    uint8_t initialWrite, initialRead, busClear, clearPulses, secondClear;
    uint8_t preStartRecovery; /* START/STOP case: 1 attempted, 0 unnecessary. */
    uint8_t retryWrite, retryRead, compareIndex, expectedByte, actualByte;
} StressResult;

typedef struct
{
    uint8_t test; /* 0..6: basic, 7..26: stress index + CASE_COUNT. */
    union
    {
        CaseResult basic;
        StressResult stress;
    } detail;
} FailureRecord;

extern volatile TestCounts masterLog[CASE_COUNT];
extern volatile TestCounts masterStressLog[STRESS_COUNT];
extern volatile FailureRecord masterNgLog[MASTER_FAILURE_LIMIT];
extern volatile uint8_t masterNgCount;
extern volatile uint8_t masterDone;
extern volatile uint32_t masterRound;
extern volatile uint8_t masterCase;
extern volatile uint32_t masterTransfers;
extern volatile TxPhase masterTxPhase;
extern volatile StopSnapshot masterStop;

void Master_Run(void);
void Master_CaptureDriverError(uint8_t error, uint8_t state);

#endif

