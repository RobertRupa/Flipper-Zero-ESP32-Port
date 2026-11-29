#pragma once

#include "esp_err.h"

esp_err_t diagnostic_input_init(void);
int diagnostic_input_read(void);
