#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_tls.h"
#include "esp_crt_bundle.h"
#include "zlib.h"
#include "zutil.h"
#include "inftrees.h"
#include "inflate.h"

#define HTTPS_BUFFER_SIZE 8192

typedef struct {
    char *response;
    int response_len;
} response_data_t;

esp_err_t _http_event_handler(esp_http_client_event_t *evt);
int http_request(char *url,char *output_buffer);
int gzip_decompress(const char *input, int input_len, char *output, int output_len,int *output_real_size);