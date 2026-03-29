idf_component_register(SRCS "cJSON.c" "http_request.c" "main.c" "zlib/adler32.c" "zlib/crc32.c" "zlib/infback.c" "zlib/inffast.c" "zlib/inflate.c" "zlib/inftrees.c" "zlib/zutil.c" "bme680/bsec/bsec_iaq.c" "bme680/bme68x/bme68x.c" "bme680/bme680.c"
			        INCLUDE_DIRS "." "zlib" "bme680/bsec" "bme680/bme68x" "bme680"
                    PRIV_REQUIRES esp_wifi spi_flash esp_driver_uart nvs_flash esp_http_client esp-tls mbedtls esp_driver_i2c lwip esp_netif esp_timer
                    )

add_prebuilt_library(prebuilt "bme680/bsec/libalgobsec.a")
target_link_libraries(${COMPONENT_LIB} PRIVATE prebuilt)