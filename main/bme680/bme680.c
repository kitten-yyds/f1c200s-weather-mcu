#include "bme68x.h"
#include "bsec_interface.h"
#include "bme680.h"
#include "bsec_iaq.h"

struct bme68x_dev bme680_dev;
struct bme68x_conf bme680_cfg;
struct bme68x_heatr_conf bme680_heater_cfg;

uint8_t work_buffer[BSEC_MAX_WORKBUFFER_SIZE];
uint32_t n_work_buffer = BSEC_MAX_WORKBUFFER_SIZE;

int8_t _bme680_i2c_read(uint8_t reg_addr, uint8_t *reg_data, uint32_t length, void *intf_ptr){
    i2c_master_dev_handle_t bme680_i2c = (i2c_master_dev_handle_t)intf_ptr;
    i2c_master_transmit_receive(bme680_i2c,&reg_addr,1,reg_data,length,1000);
    return 0;
}

int8_t _bme680_i2c_write(uint8_t reg_addr, const uint8_t *reg_data, uint32_t length, void *intf_ptr){
    i2c_master_dev_handle_t bme680_i2c = (i2c_master_dev_handle_t)intf_ptr;
    uint8_t *send_buffer = (uint8_t *)malloc(sizeof(uint8_t)*(length + 1));
    send_buffer[0] = reg_addr;
    memcpy(&send_buffer[1],reg_data,length);
    i2c_master_transmit(bme680_i2c,send_buffer,length + 1,1000);
    free(send_buffer);
    send_buffer = NULL;
    return 0;
}

void _bme680_delay_us(uint32_t period, void *intf_ptr){
    esp_rom_delay_us(period);
}

void bme680_init(i2c_master_dev_handle_t i2c_handle,bme680_data_t *output_data,SemaphoreHandle_t *struct_mutex){
    bme680_dev.intf_ptr = (void *)i2c_handle;
    bme680_dev.intf = BME68X_I2C_INTF;
    bme680_dev.read = _bme680_i2c_read;
    bme680_dev.write = _bme680_i2c_write;
    bme680_dev.delay_us = _bme680_delay_us;
    if(bme68x_init(&bme680_dev) == 0){ESP_LOGI("bme680_init","init success");}else{ESP_LOGI("bme680_init","init failed");return;}
    ESP_LOGI("bme680_init","chip id = %u,variant id = %u",bme680_dev.chip_id,bme680_dev.variant_id);
    bme680_cfg.os_temp = BME68X_OS_2X;
    bme680_cfg.os_hum = BME68X_OS_16X;
    bme680_cfg.os_pres = BME68X_OS_1X;
    bme680_cfg.filter = BME68X_FILTER_SIZE_31;
    bme680_heater_cfg.enable = BME68X_ENABLE;
    bme680_heater_cfg.heatr_temp = 300; // 300 degree Celsius
    bme680_heater_cfg.heatr_dur = 100; // in ms
    bme68x_set_heatr_conf(BME68X_FORCED_MODE,&bme680_heater_cfg,&bme680_dev);
    bme68x_set_conf(&bme680_cfg,&bme680_dev);
    ESP_LOGI("bme680_init","configuration set");

    bsec_init();
    bsec_version_t bsec_version;
    bsec_get_version(&bsec_version);
    ESP_LOGI("bme680_init","BSEC version %u.%u.%u.%u",bsec_version.major,bsec_version.minor,bsec_version.major_bugfix,bsec_version.minor_bugfix);
    bsec_set_configuration(bsec_config_iaq, sizeof(bsec_config_iaq), work_buffer, n_work_buffer);

    bsec_sensor_configuration_t requested_virtual_sensors[4];
    uint8_t n_requested_virtual_sensors = 4;
    bsec_sensor_configuration_t required_sensor_settings[BSEC_MAX_PHYSICAL_SENSOR];
    uint8_t n_required_sensor_settings = BSEC_MAX_PHYSICAL_SENSOR;
    requested_virtual_sensors[0].sensor_id = BSEC_OUTPUT_RAW_PRESSURE;
    requested_virtual_sensors[0].sample_rate = BSEC_SAMPLE_RATE_LP;
    requested_virtual_sensors[1].sensor_id = BSEC_OUTPUT_SENSOR_HEAT_COMPENSATED_TEMPERATURE;
    requested_virtual_sensors[1].sample_rate = BSEC_SAMPLE_RATE_LP;
    requested_virtual_sensors[2].sensor_id = BSEC_OUTPUT_SENSOR_HEAT_COMPENSATED_HUMIDITY;
    requested_virtual_sensors[2].sample_rate = BSEC_SAMPLE_RATE_LP;
    requested_virtual_sensors[3].sensor_id = BSEC_OUTPUT_IAQ;
    requested_virtual_sensors[3].sample_rate = BSEC_SAMPLE_RATE_LP;
    bsec_update_subscription(requested_virtual_sensors,n_requested_virtual_sensors,required_sensor_settings,&n_required_sensor_settings);
    xTaskCreate(_bme680_update_task,"bme680 update",4096,&(_bme680_task_t){output_data,struct_mutex},1,NULL);
}

void _bme680_measure(bme680_data_t *output_data,SemaphoreHandle_t *struct_mutex){
    while(1){
        bsec_bme_settings_t sensor_settings;
        bsec_sensor_control(esp_timer_get_time()*1000, &sensor_settings);
        bme680_heater_cfg.heatr_temp = sensor_settings.heater_temperature;
        bme680_heater_cfg.heatr_dur = sensor_settings.heater_duration;
        bme680_heater_cfg.enable = sensor_settings.run_gas ? BME68X_ENABLE : BME68X_DISABLE;
        bme680_cfg.os_temp = sensor_settings.temperature_oversampling;
        bme680_cfg.os_hum = sensor_settings.humidity_oversampling;
        bme680_cfg.os_pres = sensor_settings.pressure_oversampling;
        bme68x_set_heatr_conf(BME68X_FORCED_MODE, &bme680_heater_cfg, &bme680_dev);
        bme68x_set_conf(&bme680_cfg, &bme680_dev);

        bme68x_set_op_mode(BME68X_FORCED_MODE, &bme680_dev);
        vTaskDelay((sensor_settings.heater_duration + bme68x_get_meas_dur(BME68X_FORCED_MODE,&bme680_cfg,&bme680_dev)/1000)/portTICK_PERIOD_MS);

        struct bme68x_data bme680_data;
        uint8_t n_data = 1;
        bme68x_get_data(BME68X_FORCED_MODE, &bme680_data, &n_data, &bme680_dev);
        int64_t ts_ns = esp_timer_get_time() * 1000LL;
        bsec_input_t inputs[4];
        inputs[0].sensor_id = BSEC_INPUT_TEMPERATURE;
        inputs[0].signal = bme680_data.temperature;
        inputs[0].time_stamp = ts_ns;
        inputs[1].sensor_id = BSEC_INPUT_PRESSURE;
        inputs[1].signal = bme680_data.pressure;
        inputs[1].time_stamp = ts_ns;
        inputs[2].sensor_id = BSEC_INPUT_HUMIDITY;
        inputs[2].signal = bme680_data.humidity;
        inputs[2].time_stamp = ts_ns;
        inputs[3].sensor_id = BSEC_INPUT_GASRESISTOR;
        inputs[3].signal = bme680_data.gas_resistance;
        inputs[3].time_stamp = ts_ns;

        bsec_output_t output[4];
        uint8_t  n_output=4;
        bsec_library_return_t status = bsec_do_steps( inputs, 4, output, &n_output );
        if(status == BSEC_OK)
        {
            if(xSemaphoreTake(*(struct_mutex), portMAX_DELAY)){
                for(int i = 0; i < n_output; i++)
                {   
                    switch(output[i].sensor_id)
                    {
                        case BSEC_OUTPUT_IAQ:
                            //ESP_LOGI("bsec_do_steps","IAQ: %.2f, IAQ accuracy: %d", output[i].signal, output[i].accuracy);
                            output_data->iaq = output[i].signal;
                            break;
                        case BSEC_OUTPUT_SENSOR_HEAT_COMPENSATED_TEMPERATURE:
                            //ESP_LOGI("bsec_do_steps","Raw Temperature: %.2f", output[i].signal);
                            output_data->temperature = output[i].signal;
                            break;
                        case BSEC_OUTPUT_SENSOR_HEAT_COMPENSATED_HUMIDITY:
                            //ESP_LOGI("bsec_do_steps","Raw Humidity: %.2f", output[i].signal);
                            output_data->humidity = output[i].signal;
                            break;
                        case BSEC_OUTPUT_RAW_PRESSURE:
                            //ESP_LOGI("bsec_do_steps","Raw Pressure: %.2f", output[i].signal);
                            output_data->pressure = output[i].signal;
                            break;
                    }
                }
                xSemaphoreGive(*(struct_mutex));
            }
            
        }
        vTaskDelay(((sensor_settings.next_call-ts_ns)/1000000)/portTICK_PERIOD_MS);
    }
}

void _bme680_update_task(void *pvParameters){
    _bme680_task_t task_params = *(_bme680_task_t *)pvParameters;
    _bme680_measure(task_params.output_data,task_params.struct_mutex);
}