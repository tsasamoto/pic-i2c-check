#ifndef BOARD_BUS_H
#define BOARD_BUS_H

#include <stdbool.h>

bool I2C_WaitForIdle(void);
bool I2C_RecoverBus(void);

#endif
