#include "http_request.h"

response_data_t response_data = {
    .response = NULL,
    .response_len = 0,
};

esp_http_client_config_t esp_http_client_config = {
    .method = HTTP_METHOD_GET,
    .port = 443,
    .crt_bundle_attach = esp_crt_bundle_attach,
    .event_handler = _http_event_handler,
    .user_data = &response_data,
};

esp_err_t _http_event_handler(esp_http_client_event_t *evt){
    switch(evt->event_id){
        case HTTP_EVENT_ERROR: //错误事件
            ESP_LOGI("_http_event_handler", "HTTP_EVENT_ERROR");
            break;
        case HTTP_EVENT_ON_CONNECTED: // 连接成功事件
            ESP_LOGI("_http_event_handler", "HTTP_EVENT_ON_CONNECTED");
            break;
        case HTTP_EVENT_HEADERS_SENT: // 发送头事件
            ESP_LOGI("_http_event_handler", "HTTP_EVENT_HEADERS_SENT");
            break;
        case HTTP_EVENT_ON_HEADER: // 接收头事件
            ESP_LOGD("_http_event_handler", "HTTP_EVENT_ON_HEADER, key=%s, value=%s", evt->header_key, evt->header_value);
            break;
        case HTTP_EVENT_ON_DATA: // 接收数据事件
            ESP_LOGI("_http_event_handler", "HTTP_EVENT_ON_DATA, len=%d", evt->data_len);
            if(!esp_http_client_is_chunked_response(evt->client)){//不是分块的
                if(((response_data_t *)(evt->user_data))->response == NULL){//检测是否为空
                    ((response_data_t *)(evt->user_data))->response = malloc(evt->data_len);//分配空间
                    memset(((response_data_t *)(evt->user_data))->response,0,evt->data_len);//置0
                    memcpy(((response_data_t *)(evt->user_data))->response,evt->data,evt->data_len);
                    ((response_data_t *)(evt->user_data))->response_len = evt->data_len;
                }else{
                    ((response_data_t *)(evt->user_data))->response = realloc(((response_data_t *)(evt->user_data))->response, ((response_data_t *)(evt->user_data))->response_len + evt->data_len);
                    memcpy(((response_data_t *)(evt->user_data))->response + ((response_data_t *)(evt->user_data))->response_len, evt->data, evt->data_len);
                    ((response_data_t *)(evt->user_data))->response_len += evt->data_len;
                }
            }else{//分块的
                if(((response_data_t *)(evt->user_data))->response == NULL){//检测是否为空
                    ((response_data_t *)(evt->user_data))->response = malloc(evt->data_len);//分配空间
                    memset(((response_data_t *)(evt->user_data))->response,0,evt->data_len);//置0
                    memcpy(((response_data_t *)(evt->user_data))->response,evt->data,evt->data_len);
                    ((response_data_t *)(evt->user_data))->response_len = evt->data_len;
                }else{
                    ((response_data_t *)(evt->user_data))->response = realloc(((response_data_t *)(evt->user_data))->response, ((response_data_t *)(evt->user_data))->response_len + evt->data_len);
                    memcpy(((response_data_t *)(evt->user_data))->response + ((response_data_t *)(evt->user_data))->response_len, evt->data, evt->data_len);
                    ((response_data_t *)(evt->user_data))->response_len += evt->data_len;
                }
            }
            ESP_LOG_BUFFER_HEXDUMP("_http_event_handler", evt->data, evt->data_len, ESP_LOG_INFO);
            break;
        case HTTP_EVENT_ON_FINISH: // 完成事件
            ESP_LOGI("_http_event_handler", "HTTP_EVENT_ON_FINISH");
            break;  
        case HTTP_EVENT_DISCONNECTED: // 断开连接事件
            ESP_LOGI("_http_event_handler", "HTTP_EVENT_DISCONNECTED");
            break;
        case HTTP_EVENT_REDIRECT: // 重定向事件
            ESP_LOGD("_http_event_handler", "HTTP_EVENT_REDIRECT");
            break;
    }
    return ESP_OK;
}

int http_request(char *url,char *output_buffer){
    esp_http_client_config.url = url;
    esp_http_client_handle_t esp_http_client_handle = esp_http_client_init(&esp_http_client_config);

    esp_http_client_perform(esp_http_client_handle);
    
    ESP_LOG_BUFFER_HEXDUMP("http_request",response_data.response,response_data.response_len, ESP_LOG_INFO);
    ESP_LOGI("http_request", "Response Len: %d", response_data.response_len);
    esp_http_client_cleanup(esp_http_client_handle);

    int real_size = 0;
    gzip_decompress(response_data.response, response_data.response_len,output_buffer,8192,&real_size);

    free(response_data.response);response_data.response = NULL;
    response_data.response_len = 0;
    
    return real_size;
}

int gzip_decompress(const char *input, int input_len, char *output, int output_buffer_size,int *output_real_size){
    int err = 0;
    z_stream g_stream = {0};
    g_stream.zalloc = NULL;
    g_stream.zfree = NULL;
    g_stream.opaque = NULL;
    g_stream.next_in = (Bytef *)input;
    g_stream.avail_in = (uInt)input_len;
    g_stream.next_out = (Bytef *)output;
    g_stream.avail_out = (uInt)output_buffer_size;

    int ret = inflateInit2(&g_stream,32 + MAX_WBITS);
    if (ret != Z_OK) return ret;

    while(g_stream.total_out < output_buffer_size-1 && g_stream.total_in < input_len) {
        g_stream.avail_in = g_stream.avail_out = 1;
        if((err = inflate(&g_stream, Z_NO_FLUSH)) == Z_STREAM_END) {
            break;
        }
        if(err != Z_OK) {
            return err;
        }
    }

    if((err=inflateEnd(&g_stream)) != Z_OK) {
        return err;
    }

    *output_real_size = g_stream.total_out;
    ((char*)output)[*output_real_size] = '\0';

    ESP_LOGI("gzip","size=%d",*output_real_size);
    ESP_LOGI("gzip","text=%s",output);
    return Z_OK;
}