#include <stdio.h>
#include <inttypes.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "driver/i2c_master.h"
#include "bme68x.h"
#include "bsec_interface.h"

typedef struct {
    float temperature;
    float pressure;
    float humidity;
    float iaq;
}bme680_data_t;

typedef struct {
    bme680_data_t *output_data;
    SemaphoreHandle_t *struct_mutex;
}_bme680_task_t;

int8_t _bme680_i2c_read(uint8_t reg_addr, uint8_t *reg_data, uint32_t length, void *intf_ptr);
int8_t _bme680_i2c_write(uint8_t reg_addr, const uint8_t *reg_data, uint32_t length, void *intf_ptr);
void _bme680_delay_us(uint32_t period, void *intf_ptr);
void _bme680_measure(bme680_data_t *output_data,SemaphoreHandle_t *struct_mutex);
void _bme680_update_task(void *pvParameters);
void bme680_init(i2c_master_dev_handle_t i2c_handle,bme680_data_t *output_data,SemaphoreHandle_t *struct_mutex);