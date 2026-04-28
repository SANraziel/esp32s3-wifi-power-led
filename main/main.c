#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"

#include "esp_log.h"
#include "esp_err.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_http_server.h"
#include "nvs_flash.h"
#include "nvs.h"

#include "driver/gpio.h"

#define TAG "APP"

/*
 * GPIO definition
 */
#define PIN_POWER       40      // POWER, keep system power on
#define PIN_LP_EN       13      // LP_EN, enable LED power path
#define PIN_EN_LED      21      // EN_LED, enable LED
#define PIN_PROV_BTN    1       // SY-, long press to enter WiFi config mode
#define PIN_KEYPOW      3       // KEY_POW, long press to shutdown

/*
 * WiFi default credentials
 */
#define DEFAULT_WIFI_SSID   "GTSWIFI"
#define DEFAULT_WIFI_PASS   "12345678"

/*
 * Provisioning SoftAP
 */
#define PROV_AP_SSID        "ESP32S3-SETUP"
#define PROV_AP_PASS        "12345678"

/*
 * Button config
 */
#define BUTTON_ACTIVE_LEVEL     0
#define LONG_PRESS_TIME_MS      3000
#define BUTTON_SCAN_PERIOD_MS   50

#define WIFI_CONNECTED_BIT      BIT0

static EventGroupHandle_t s_wifi_event_group;
static httpd_handle_t s_http_server = NULL;

static char s_wifi_ssid[33] = DEFAULT_WIFI_SSID;
static char s_wifi_pass[65] = DEFAULT_WIFI_PASS;

static bool s_provisioning_started = false;
static bool s_wifi_connected = false;

/*
 * ------------------------------------------------------------
 * GPIO
 * ------------------------------------------------------------
 */

static void gpio_init_all(void)
{
    gpio_config_t out_conf = {
        .pin_bit_mask =
            (1ULL << PIN_POWER) |
            (1ULL << PIN_LP_EN) |
            (1ULL << PIN_EN_LED),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&out_conf);

    /*
     * Keep power immediately.
     */
    gpio_set_level(PIN_POWER, 1);

    /*
     * LED off before WiFi connected.
     */
    gpio_set_level(PIN_LP_EN, 0);
    gpio_set_level(PIN_EN_LED, 0);

    gpio_config_t in_conf = {
        .pin_bit_mask =
            (1ULL << PIN_PROV_BTN) |
            (1ULL << PIN_KEYPOW),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&in_conf);

    ESP_LOGI(TAG, "GPIO init done. POWER=GPIO%d, LP_EN=GPIO%d, EN_LED=GPIO%d, PROV_BTN=GPIO%d, KEYPOW=GPIO%d",
             PIN_POWER, PIN_LP_EN, PIN_EN_LED, PIN_PROV_BTN, PIN_KEYPOW);
}

static void led_on(void)
{
    gpio_set_level(PIN_LP_EN, 1);
    gpio_set_level(PIN_EN_LED, 1);
    ESP_LOGI(TAG, "LED ON: LP_EN=1, EN_LED=1");
}

static void led_off(void)
{
    gpio_set_level(PIN_LP_EN, 0);
    gpio_set_level(PIN_EN_LED, 0);
    ESP_LOGI(TAG, "LED OFF: LP_EN=0, EN_LED=0");
}

static void shutdown_power(void)
{
    ESP_LOGW(TAG, "Shutdown requested");

    led_off();

    vTaskDelay(pdMS_TO_TICKS(200));

    /*
     * Release power hold.
     */
    gpio_set_level(PIN_POWER, 0);

    ESP_LOGW(TAG, "POWER GPIO%d set LOW", PIN_POWER);

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

/*
 * ------------------------------------------------------------
 * NVS WiFi credentials
 * ------------------------------------------------------------
 */

static esp_err_t load_wifi_credentials(void)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("wifi_cfg", NVS_READONLY, &nvs);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "No saved WiFi config, use default WiFi");
        strcpy(s_wifi_ssid, DEFAULT_WIFI_SSID);
        strcpy(s_wifi_pass, DEFAULT_WIFI_PASS);
        return err;
    }

    size_t ssid_len = sizeof(s_wifi_ssid);
    size_t pass_len = sizeof(s_wifi_pass);

    esp_err_t err1 = nvs_get_str(nvs, "ssid", s_wifi_ssid, &ssid_len);
    esp_err_t err2 = nvs_get_str(nvs, "pass", s_wifi_pass, &pass_len);

    nvs_close(nvs);

    if (err1 == ESP_OK && err2 == ESP_OK && strlen(s_wifi_ssid) > 0) {
        ESP_LOGI(TAG, "Loaded WiFi from NVS: SSID=%s", s_wifi_ssid);
        return ESP_OK;
    }

    ESP_LOGW(TAG, "Saved WiFi invalid, use default WiFi");
    strcpy(s_wifi_ssid, DEFAULT_WIFI_SSID);
    strcpy(s_wifi_pass, DEFAULT_WIFI_PASS);
    return ESP_FAIL;
}

static esp_err_t save_wifi_credentials(const char *ssid, const char *pass)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("wifi_cfg", NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
        return err;
    }

    nvs_set_str(nvs, "ssid", ssid);
    nvs_set_str(nvs, "pass", pass);
    err = nvs_commit(nvs);
    nvs_close(nvs);

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "WiFi credentials saved: SSID=%s", ssid);
    } else {
        ESP_LOGE(TAG, "nvs_commit failed: %s", esp_err_to_name(err));
    }

    return err;
}

/*
 * ------------------------------------------------------------
 * URL decode
 * ------------------------------------------------------------
 */

static int hex_to_int(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void url_decode(char *dst, const char *src, size_t dst_size)
{
    size_t di = 0;

    for (size_t si = 0; src[si] != '\0' && di + 1 < dst_size; si++) {
        if (src[si] == '+') {
            dst[di++] = ' ';
        } else if (src[si] == '%' && src[si + 1] && src[si + 2]) {
            int hi = hex_to_int(src[si + 1]);
            int lo = hex_to_int(src[si + 2]);
            if (hi >= 0 && lo >= 0) {
                dst[di++] = (char)((hi << 4) | lo);
                si += 2;
            } else {
                dst[di++] = src[si];
            }
        } else {
            dst[di++] = src[si];
        }
    }

    dst[di] = '\0';
}

/*
 * ------------------------------------------------------------
 * WiFi
 * ------------------------------------------------------------
 */

static void wifi_connect_sta(void)
{
    wifi_config_t sta_config = {0};

    strncpy((char *)sta_config.sta.ssid, s_wifi_ssid, sizeof(sta_config.sta.ssid) - 1);
    strncpy((char *)sta_config.sta.password, s_wifi_pass, sizeof(sta_config.sta.password) - 1);

    sta_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    sta_config.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;

    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_config));

    ESP_LOGI(TAG, "Connecting to WiFi SSID: %s", s_wifi_ssid);

    esp_wifi_disconnect();
    esp_wifi_connect();
}

static void wifi_event_handler(
    void *arg,
    esp_event_base_t event_base,
    int32_t event_id,
    void *event_data)
{
    if (event_base == WIFI_EVENT) {
        switch (event_id) {
        case WIFI_EVENT_STA_START:
            ESP_LOGI(TAG, "WIFI_EVENT_STA_START");
            wifi_connect_sta();
            break;

        case WIFI_EVENT_STA_DISCONNECTED:
            ESP_LOGW(TAG, "WiFi disconnected");
            s_wifi_connected = false;
            xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);

            /*
             * WiFi disconnected: LED off.
             */
            led_off();

            /*
             * Keep trying in STA mode.
             */
            vTaskDelay(pdMS_TO_TICKS(1000));
            esp_wifi_connect();
            break;

        default:
            break;
        }
    } else if (event_base == IP_EVENT) {
        if (event_id == IP_EVENT_STA_GOT_IP) {
            ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
            ESP_LOGI(TAG, "Got IP: " IPSTR, IP2STR(&event->ip_info.ip));

            s_wifi_connected = true;
            xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);

            /*
             * WiFi connected: LED on.
             */
            led_on();
        }
    }
}

static void wifi_init_sta(void)
{
    s_wifi_event_group = xEventGroupCreate();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT,
        ESP_EVENT_ANY_ID,
        &wifi_event_handler,
        NULL,
        NULL));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT,
        IP_EVENT_STA_GOT_IP,
        &wifi_event_handler,
        NULL,
        NULL));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());
}

/*
 * ------------------------------------------------------------
 * HTTP provisioning server
 * ------------------------------------------------------------
 */

static esp_err_t root_get_handler(httpd_req_t *req)
{
    char html[4096];
    char *p = html;
    size_t remain = sizeof(html);

    int n = snprintf(p, remain,
        "<