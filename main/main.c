/*
 * SPDX-FileCopyrightText: 2010-2022 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: CC0-1.0
 */

#include <stdio.h>
#include <inttypes.h>
#include <string.h>
#include <stdbool.h>
#include <time.h>
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_flash.h"
#include "esp_system.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_http_client.h"
#include "esp_tls.h"
#include "esp_crt_bundle.h"
#include "esp_sntp.h"
#include "nvs_flash.h"
#include "esp_netif_sntp.h"
#include "driver/uart.h"
#include "driver/i2c_master.h"
#include "http_request.h"
#include "cJSON.h"
#include "bme680.h"

#define UART_BUFFER_SIZE 1024
#define HEADER "START"
#define ENDER "END"

bool is_wifi_connected = false;
char url_now[256];
char url_hourly[256];
char url_forecast[256];

void init_uart(QueueHandle_t *uart_queue);
void time_sync_notification_cb(struct timeval *tv);
void get_uart(char *buffer,int buffer_size);
void wifi_callback(void *event_handler_arg,esp_event_base_t event_base,int32_t event_id,void *event_data);
void init_urls();
void now_weather_request();
void hourly_weather_request();
void forecast_weather_request();
void connect_wifi();
void set_wifi(char *buffer);
void get_wifi();
void get_wifi_state();
void set_api(char *buffer);
void get_api();
void update_time();
void get_time();
void get_local_weather();

i2c_master_bus_config_t i2c_config = {
    .clk_source = I2C_CLK_SRC_DEFAULT,
    .i2c_port = -1,
    .scl_io_num = 3,
    .sda_io_num = 10,
    .glitch_ignore_cnt = 7,
    .flags.enable_internal_pullup = true,
};

i2c_master_bus_handle_t i2c_handle;

i2c_device_config_t bme680_i2c_config = {
    .dev_addr_length = I2C_ADDR_BIT_LEN_7,
    .device_address = 0x76,
    .scl_speed_hz = 100000,//100kHz
};

i2c_master_dev_handle_t bme680_handle;

bme680_data_t bme680_output_data;
SemaphoreHandle_t bme680_mutex;

void app_main(void){
    /*初始化wifi以及相关依赖*/
    nvs_flash_init();//初始化nvs
    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t wifi_cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&wifi_cfg);
    esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_STA_START, wifi_callback, NULL, NULL);
    esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, wifi_callback, NULL, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_callback, NULL, NULL);
    esp_wifi_set_mode(WIFI_MODE_STA);
    /*初始化外设以及新建设备*/
    i2c_new_master_bus(&i2c_config, &i2c_handle);
    i2c_master_bus_add_device(i2c_handle, &bme680_i2c_config, &bme680_handle);
    bme680_mutex = xSemaphoreCreateMutex();
    bme680_init(bme680_handle, &bme680_output_data,&bme680_mutex);
    /*初始化串口*/
    QueueHandle_t uart_queue;
    init_uart(&uart_queue);
    char *buffer = (char *)malloc(UART_BUFFER_SIZE);memset(buffer,0,UART_BUFFER_SIZE);

    vTaskDelay(20*1000 / portTICK_PERIOD_MS); // Wait for 20 seconds before starting the main loop
    uart_flush(UART_NUM_1);
    ESP_LOGI("app_main","Initialization complete, entering main loop");
    while(1){
        get_uart(buffer,UART_BUFFER_SIZE);
        /*COMMAND LIST:
        {"request": "connect wifi"}1
        {"request": "set wifi", "ssid": "your_ssid", "password": "your_password"}1
        {"request": "get wifi"}1
        {"request": "get wifi state"}1
        {"request": "set api", "api_host": "your_api_host", "api_key": "your_api_key", "city_id": "your_city_id"}1
        {"request": "get api"}1
        {"request": "local weather"}1
        {"request": "now weather"}1
        {"request": "hourly weather"}1
        {"request": "forecast weather"}1
        {"request": "update time"}1
        {"request": "get time"}1
        {"request": "init urls"}1
        */
        if(strstr(buffer,"{\"request\": \"local weather\"}") != NULL){
            get_local_weather();
        }else if(strstr(buffer,"{\"request\": \"now weather\"}") != NULL){
            now_weather_request();
        }else if(strstr(buffer,"{\"request\": \"hourly weather\"}") != NULL){
            hourly_weather_request();
        }else if(strstr(buffer,"{\"request\": \"forecast weather\"}") != NULL){
            forecast_weather_request();
        }else if(strstr(buffer,"{\"request\": \"connect wifi\"}") != NULL){
            connect_wifi();
        }else if(strstr(buffer,"{\"request\": \"set wifi\",") != NULL){
            set_wifi(buffer);
        }else if(strstr(buffer,"{\"request\": \"get wifi\"}") != NULL){
            get_wifi();
        }else if(strstr(buffer,"{\"request\": \"get wifi state\"}") != NULL){
            get_wifi_state();
        }else if(strstr(buffer,"{\"request\": \"set api\",") != NULL){
            set_api(buffer);
        }else if(strstr(buffer,"{\"request\": \"get api\"}") != NULL){
            get_api();
        }else if(strstr(buffer,"{\"request\": \"update time\"}") != NULL){
            update_time();
        }else if(strstr(buffer,"{\"request\": \"get time\"}") != NULL){
            get_time();
        }else if(strstr(buffer,"{\"request\": \"init urls\"}") != NULL){
            init_urls();
        }
    }
}

void get_local_weather(){
    char send_buffer[128] = {0};
    if(xSemaphoreTake(bme680_mutex,portMAX_DELAY)){
        sprintf(send_buffer,"START{\"temp\": \"%.2f\", \"humi\": \"%.2f\", \"press\": \"%.2f\", \"aqi\": \"%.2f\"}END",bme680_output_data.temperature,bme680_output_data.humidity,bme680_output_data.pressure,bme680_output_data.iaq);
        uart_write_bytes(UART_NUM_1,send_buffer,strlen(send_buffer));
        xSemaphoreGive(bme680_mutex);
    }
}

void get_time(){
    time_t now = 0;
    time(&now);
    char send_buffer[128] = {0};
    sprintf(send_buffer,"START{\"time\": \"%lld\"}END",now);
    uart_write_bytes(UART_NUM_1,send_buffer,strlen(send_buffer));
}

void update_time(){
    esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG("ntp.aliyun.com");
    config.sync_cb = time_sync_notification_cb;
    esp_netif_sntp_init(&config);

    int retry = 0;
    while((sntp_get_sync_status() != SNTP_SYNC_STATUS_COMPLETED)&&(retry < 50)){
        vTaskDelay(100 / portTICK_PERIOD_MS);
        retry++;
    }
    uart_write_bytes(UART_NUM_1,"START{\"replay\": \"ok\"}END",strlen("START{\"replay\": \"ok\"}END"));
}

void time_sync_notification_cb(struct timeval *tv){
    ESP_LOGI("time_sync_notification_cb", "time is sync: %lld 秒", (long long)tv->tv_sec);
}

void init_urls(){
    nvs_handle_t nvs_handle;
    esp_err_t nvs_err = nvs_open("api_config",NVS_READONLY,&nvs_handle);
    if(nvs_err == ESP_ERR_NVS_NOT_FOUND){
        ESP_LOGI("init_urls","api_config not found, init default values");
        nvs_open("api_config",NVS_READWRITE,&nvs_handle);
        nvs_set_str(nvs_handle,"api_host","");
        nvs_set_str(nvs_handle,"api_key","");
        nvs_set_str(nvs_handle,"city_id","");
        nvs_close(nvs_handle);
        uart_write_bytes(UART_NUM_1,"START{\"replay\": \"false\"}END",strlen("START{\"replay\": \"false\"}END"));
        return;
    }
    size_t host_size;
    size_t key_size;
    size_t city_id_size;
    nvs_get_str(nvs_handle,"api_host",NULL,&host_size);
    nvs_get_str(nvs_handle,"api_key",NULL,&key_size);
    nvs_get_str(nvs_handle,"city_id",NULL,&city_id_size);
    if(host_size == 0 || key_size == 0 || city_id_size == 0){
        nvs_close(nvs_handle);
        uart_write_bytes(UART_NUM_1,"START{\"replay\": \"false\"}END",strlen("START{\"replay\": \"false\"}END"));
        return;
    }
    char *api_host = (char *)malloc(host_size);memset(api_host,0,host_size);
    char *api_key = (char *)malloc(key_size);memset(api_key,0,key_size);
    char *city_id = (char *)malloc(city_id_size);memset(city_id,0,city_id_size);
    nvs_get_str(nvs_handle,"api_host",api_host,&host_size);
    nvs_get_str(nvs_handle,"api_key",api_key,&key_size);
    nvs_get_str(nvs_handle,"city_id",city_id,&city_id_size);
    nvs_close(nvs_handle);
    sprintf(url_now,"https://%s/v7/weather/now?location=%s&key=%s",api_host,city_id,api_key);
    sprintf(url_hourly,"https://%s/v7/weather/24h?location=%s&key=%s",api_host,city_id,api_key);
    sprintf(url_forecast,"https://%s/v7/weather/7d?location=%s&key=%s",api_host,city_id,api_key);
    ESP_LOGI("init_urls","url_now: %s",url_now);
    uart_write_bytes(UART_NUM_1,"START{\"replay\": \"ok\"}END",strlen("START{\"replay\": \"ok\"}END"));
    free(api_host);api_host = NULL;
    free(api_key);api_key = NULL;
    free(city_id);city_id = NULL;
}

void get_api(){
    nvs_handle_t nvs_handle;
    nvs_open("api_config",NVS_READWRITE,&nvs_handle);
    size_t host_size;
    size_t key_size;
    size_t city_id_size;
    esp_err_t err;
    err = nvs_get_str(nvs_handle,"api_host",NULL,&host_size);
    if(err == ESP_ERR_NVS_NOT_FOUND){
        nvs_set_str(nvs_handle,"api_host","");
        nvs_get_str(nvs_handle,"api_host",NULL,&host_size);
    }
    err = nvs_get_str(nvs_handle,"api_key",NULL,&key_size);
    if(err == ESP_ERR_NVS_NOT_FOUND){
        nvs_set_str(nvs_handle,"api_key","");
        nvs_get_str(nvs_handle,"api_key",NULL,&key_size);
    }
    err = nvs_get_str(nvs_handle,"city_id",NULL,&city_id_size);
    if(err == ESP_ERR_NVS_NOT_FOUND){
        nvs_set_str(nvs_handle,"city_id","");
        nvs_get_str(nvs_handle,"city_id",NULL,&city_id_size);
    }
    char *api_host = (char *)malloc(host_size);memset(api_host,0,host_size);
    char *api_key = (char *)malloc(key_size);memset(api_key,0,key_size);
    char *city_id = (char *)malloc(city_id_size);memset(city_id,0,city_id_size);
    nvs_get_str(nvs_handle,"api_host",api_host,&host_size);
    nvs_get_str(nvs_handle,"api_key",api_key,&key_size);
    nvs_get_str(nvs_handle,"city_id",city_id,&city_id_size);
    nvs_close(nvs_handle);
    char send_buffer[256] = {0};
    sprintf(send_buffer,"START{\"api_host\": \"%s\",\"api_key\": \"%s\",\"city_id\": \"%s\"}END",api_host,api_key,city_id);
    uart_write_bytes(UART_NUM_1,send_buffer,strlen(send_buffer));
    free(api_host);api_host = NULL;
    free(api_key);api_key = NULL;
    free(city_id);city_id = NULL;
}

void set_api(char *buffer){
    cJSON *json = cJSON_Parse(buffer);
    if(json == NULL){
        ESP_LOGW("set_api","invalid json");
        return;
    }
    cJSON *api_host = cJSON_GetObjectItem(json,"api_host");
    cJSON *api_key = cJSON_GetObjectItem(json,"api_key");
    cJSON *city_id = cJSON_GetObjectItem(json,"city_id");
    if(!api_host || !api_key || !city_id || !api_host->valuestring || !api_key->valuestring || !city_id->valuestring){
        ESP_LOGW("set_api","missing api fields");
        cJSON_Delete(json);
        uart_write_bytes(UART_NUM_1,"START{\"replay\": \"false\"}END",strlen("START{\"replay\": \"false\"}END"));
        return;
    }
    char api_host_str[128] = {0};
    char api_key_str[128] = {0};
    char city_id_str[64] = {0};
    snprintf(api_host_str, sizeof(api_host_str), "%s", api_host->valuestring);
    snprintf(api_key_str, sizeof(api_key_str), "%s", api_key->valuestring);
    snprintf(city_id_str, sizeof(city_id_str), "%s", city_id->valuestring);
    nvs_handle_t nvs_handle;
    if (nvs_open("api_config",NVS_READWRITE,&nvs_handle) == ESP_OK) {
        nvs_set_str(nvs_handle,"api_host",api_host_str);
        nvs_set_str(nvs_handle,"api_key",api_key_str);
        nvs_set_str(nvs_handle,"city_id",city_id_str);
        nvs_commit(nvs_handle);
        nvs_close(nvs_handle);
    } else {
        ESP_LOGW("set_api","nvs_open failed");
        cJSON_Delete(json);
        uart_write_bytes(UART_NUM_1,"START{\"replay\": \"false\"}END",strlen("START{\"replay\": \"false\"}END"));
        return;
    }
    cJSON_Delete(json);
    uart_write_bytes(UART_NUM_1,"START{\"replay\": \"ok\"}END",strlen("START{\"replay\": \"ok\"}END"));
}

void get_wifi_state(){
    if(is_wifi_connected){
        uart_write_bytes(UART_NUM_1,"START{\"replay\": \"ok\"}END",strlen("START{\"replay\": \"ok\"}END"));
    }else{
        uart_write_bytes(UART_NUM_1,"START{\"replay\": \"false\"}END",strlen("START{\"replay\": \"false\"}END"));
    }
}

void get_wifi(){
    nvs_handle_t nvs_handle;
    esp_err_t nvs_err = nvs_open("wifi_config",NVS_READWRITE,&nvs_handle);
    size_t ssid_size;
    size_t pass_size;
    esp_err_t err = nvs_get_str(nvs_handle,"ssid",NULL,&ssid_size);
    if(err == ESP_ERR_NVS_NOT_FOUND){
        nvs_set_str(nvs_handle,"ssid","");
        nvs_get_str(nvs_handle,"ssid",NULL,&ssid_size);
    }
    err = nvs_get_str(nvs_handle,"pass",NULL,&pass_size);
    if(err == ESP_ERR_NVS_NOT_FOUND){
        nvs_set_str(nvs_handle,"pass","");
        nvs_get_str(nvs_handle,"pass",NULL,&pass_size);
    }
    char *ssid = (char *)malloc(ssid_size);memset(ssid,0,ssid_size);
    char *pass = (char *)malloc(pass_size);memset(pass,0,pass_size);
    nvs_get_str(nvs_handle,"ssid",ssid,&ssid_size);
    nvs_get_str(nvs_handle,"pass",pass,&pass_size);
    nvs_close(nvs_handle);
    char send_buffer[256] = {0}; 
    sprintf(send_buffer,"START{\"ssid\": \"%s\",\"pass\": \"%s\"}END",ssid,pass);
    uart_write_bytes(UART_NUM_1,send_buffer,strlen(send_buffer));
    free(ssid);ssid = NULL;
    free(pass);pass = NULL;
}

void connect_wifi(){
    nvs_handle_t nvs_handle;
    esp_err_t nvs_err = nvs_open("wifi_config",NVS_READWRITE,&nvs_handle);
    if(nvs_err == ESP_ERR_NVS_NOT_FOUND){
        nvs_open("wifi_config",NVS_READWRITE,&nvs_handle);
        nvs_set_str(nvs_handle,"ssid","");
        nvs_set_str(nvs_handle,"pass","");
        nvs_close(nvs_handle);
        uart_write_bytes(UART_NUM_1,"START{\"replay\": \"false\"}END",strlen("START{\"replay\": \"false\"}END"));
        return;
    }
    size_t ssid_size;
    size_t pass_size;
    nvs_get_str(nvs_handle,"ssid",NULL,&ssid_size);
    nvs_get_str(nvs_handle,"pass",NULL,&pass_size);
    if(ssid_size == 1 || pass_size == 1){
        nvs_close(nvs_handle);
        uart_write_bytes(UART_NUM_1,"START{\"replay\": \"false\"}END",strlen("START{\"replay\": \"false\"}END"));
        return;
    }
    char *ssid = (char *)malloc(ssid_size);memset(ssid,0,ssid_size);
    char *pass = (char *)malloc(pass_size);memset(pass,0,pass_size);
    nvs_get_str(nvs_handle,"ssid",ssid,&ssid_size);
    nvs_get_str(nvs_handle,"pass",pass,&pass_size);
    nvs_close(nvs_handle);
    /* prepare wifi_config and copy ssid/password safely */
    wifi_config_t wifi_config;
    memset(&wifi_config, 0, sizeof(wifi_config));
    /* copy with bounds checking and ensure null-termination */
    snprintf((char *)wifi_config.sta.ssid, sizeof(wifi_config.sta.ssid), "%s", ssid);
    snprintf((char *)wifi_config.sta.password, sizeof(wifi_config.sta.password), "%s", pass);
    /* free temporary buffers */
    free(ssid);ssid = NULL;
    free(pass);pass = NULL;
    esp_wifi_set_config(ESP_IF_WIFI_STA,&wifi_config);
    esp_wifi_start();
    esp_wifi_connect();
    for(int i = 0;i < 100;i++){
        vTaskDelay(100 / portTICK_PERIOD_MS);
        if(is_wifi_connected){
            uart_write_bytes(UART_NUM_1,"START{\"replay\": \"ok\"}END",strlen("START{\"replay\": \"ok\"}END"));
            return;
        }
    }
    uart_write_bytes(UART_NUM_1,"START{\"replay\": \"false\"}END",strlen("START{\"replay\": \"false\"}END"));
}

void set_wifi(char *buffer){
    if(!buffer){
        ESP_LOGW("set_wifi","null buffer");
        return;
    }
    cJSON *json = cJSON_Parse(buffer);
    if(!json){
        ESP_LOGW("set_wifi","invalid json");
        uart_write_bytes(UART_NUM_1,"START{\"replay\": \"false\"}END",strlen("START{\"replay\": \"false\"}END"));
        return;
    }
    cJSON *ssid_item = cJSON_GetObjectItem(json,"ssid");
    cJSON *pass_item = cJSON_GetObjectItem(json,"password");
    if(!ssid_item || !pass_item || !ssid_item->valuestring || !pass_item->valuestring){
        ESP_LOGW("set_wifi","missing fields");
        cJSON_Delete(json);
        uart_write_bytes(UART_NUM_1,"START{\"replay\": \"false\"}END",strlen("START{\"replay\": \"false\"}END"));
        return;
    }
    char ssid[32] = {0};
    char password[64] = {0};
    snprintf(ssid, sizeof(ssid), "%s", ssid_item->valuestring);
    snprintf(password, sizeof(password), "%s", pass_item->valuestring);
    printf("set wifi ssid:%s password:****\n",ssid);
    nvs_handle_t nvs_handle;
    if (nvs_open("wifi_config",NVS_READWRITE,&nvs_handle) == ESP_OK){
        nvs_set_str(nvs_handle,"ssid",ssid);
        nvs_set_str(nvs_handle,"pass",password);
        nvs_commit(nvs_handle);
        nvs_close(nvs_handle);
    } else {
        ESP_LOGW("set_wifi","nvs_open failed");
        cJSON_Delete(json);
        uart_write_bytes(UART_NUM_1,"START{\"replay\": \"false\"}END",strlen("START{\"replay\": \"false\"}END"));
        return;
    }
    cJSON_Delete(json);
    uart_write_bytes(UART_NUM_1,"START{\"replay\": \"ok\"}END",strlen("START{\"replay\": \"ok\"}END"));
}

void now_weather_request(){
    char *http_buffer = (char *)malloc(8192);memset(http_buffer,0,8192);
    int tmp_size = http_request(url_now,http_buffer);
    uart_write_bytes(UART_NUM_1,"START",strlen("START"));
    uart_write_bytes(UART_NUM_1,http_buffer,tmp_size);
    uart_write_bytes(UART_NUM_1,"END",strlen("END"));
    free(http_buffer);http_buffer = NULL;
}

void hourly_weather_request(){
    char *http_buffer = (char *)malloc(8192);memset(http_buffer,0,8192);
    int tmp_size = http_request(url_hourly,http_buffer);
    uart_write_bytes(UART_NUM_1,"START",strlen("START"));
    uart_write_bytes(UART_NUM_1,http_buffer,tmp_size);
    uart_write_bytes(UART_NUM_1,"END",strlen("END"));
    free(http_buffer);http_buffer = NULL;
}

void forecast_weather_request(){
    char *http_buffer = (char *)malloc(8192);memset(http_buffer,0,8192);
    int tmp_size = http_request(url_forecast,http_buffer);
    uart_write_bytes(UART_NUM_1,"START",strlen("START"));
    uart_write_bytes(UART_NUM_1,http_buffer,tmp_size);
    uart_write_bytes(UART_NUM_1,"END",strlen("END"));
    free(http_buffer);http_buffer = NULL;
}

void init_uart(QueueHandle_t *uart_queue){
    uart_driver_install(UART_NUM_1, UART_BUFFER_SIZE, UART_BUFFER_SIZE, 10, uart_queue, 0);
    uart_config_t uart_config = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = 122,
    };
    uart_param_config(UART_NUM_1, &uart_config);
    uart_set_pin(UART_NUM_1,1,0,UART_PIN_NO_CHANGE,UART_PIN_NO_CHANGE);
}

void get_uart(char *buffer,int buffer_size){
    char *tmp_buffer = (char *)malloc(buffer_size);memset(tmp_buffer,0,buffer_size);
    int real_size = 0;
    while(1){
        int tmp_real_size = uart_read_bytes(UART_NUM_1, tmp_buffer + real_size, buffer_size - real_size, 100);
        if(tmp_real_size >= 0){
            real_size += tmp_real_size;
        }
        if(strstr(tmp_buffer,HEADER) != NULL && strstr(tmp_buffer,ENDER) != NULL){
            break;
        }
    }
    ESP_LOGI("get_uart","Received UART data: %s", tmp_buffer);
    memcpy(buffer,strstr(tmp_buffer,HEADER)+strlen(HEADER),strlen(tmp_buffer)-strlen(HEADER)-strlen(ENDER));
    free(tmp_buffer);
    tmp_buffer = NULL;
}

void wifi_callback(void *event_handler_arg,esp_event_base_t event_base,int32_t event_id,void *event_data){
	static uint8_t connect_count = 0;
	// WIFI 启动成功
	if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START)
	{
		ESP_LOGI("WIFI_EVENT", "WIFI_EVENT_STA_START");
		ESP_ERROR_CHECK(esp_wifi_connect());
	}
	// WIFI 连接失败
	if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED)
	{
		ESP_LOGI("WIFI_EVENT", "WIFI_EVENT_STA_DISCONNECTED");
		connect_count++;
		if (connect_count < 6)
		{
			ESP_ERROR_CHECK(esp_wifi_connect());
		}
		else{
			ESP_LOGI("WIFI_EVENT", "WIFI_EVENT_STA_DISCONNECTED 10 times");
		}
        is_wifi_connected = false;
	}
	// WIFI 连接成功(获取到了IP)
	if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP)
	{
		ESP_LOGI("WIFI_EVENT", "WIFI_EVENT_STA_GOT_IP");
		ip_event_got_ip_t *info = (ip_event_got_ip_t *)event_data;
		ESP_LOGI("WIFI_EVENT", "got ip:" IPSTR "", IP2STR(&info->ip_info.ip));
        is_wifi_connected = true;
	}
}