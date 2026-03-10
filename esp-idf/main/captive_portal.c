#include "captive_portal.h"
#include "nvs_config.h"
#include "config.h"

#include <string.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_http_server.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"

static const char *TAG = "PORTAL";

// ==========================================
// HTML page (embedded as C string)
// ==========================================

static const char HTML_PAGE[] =
    "<!DOCTYPE html>"
    "<html><head>"
    "<meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>SmartIOT Setup</title>"
    "<style>"
    "*{box-sizing:border-box;margin:0;padding:0}"
    "body{font-family:-apple-system,sans-serif;background:#1a1a2e;color:#eee;padding:20px}"
    ".c{max-width:400px;margin:0 auto}"
    "h1{text-align:center;color:#0ff;margin-bottom:20px;font-size:1.5em}"
    "h2{color:#0af;margin:15px 0 8px;font-size:1.1em}"
    "label{display:block;margin:8px 0 3px;font-size:.9em;color:#aaa}"
    "input,select{width:100%%;padding:10px;border:1px solid #333;border-radius:6px;"
    "background:#16213e;color:#eee;font-size:1em;margin-bottom:5px}"
    "input:focus{border-color:#0ff;outline:none}"
    "button{width:100%%;padding:12px;border:none;border-radius:6px;background:#0ff;"
    "color:#000;font-size:1.1em;font-weight:bold;cursor:pointer;margin-top:15px}"
    "button:active{background:#0aa}"
    ".scan-btn{background:#0af;margin-top:5px;padding:8px;font-size:.9em}"
    "#nets{margin-top:5px}"
    ".msg{text-align:center;padding:20px;color:#0f0;font-size:1.2em}"
    "</style></head><body>"
    "<div class='c'>"
    "<h1>SmartIOT Setup</h1>"
    "<form method='POST' action='/save'>"
    "<h2>WiFi</h2>"
    "<label>SSID</label>"
    "<input name='ssid' id='ssid' required placeholder='WiFi network name'>"
    "<button type='button' class='scan-btn' onclick='scan()'>Scan Networks</button>"
    "<div id='nets'></div>"
    "<label>Password</label>"
    "<input name='wifi_pass' type='password' placeholder='WiFi password'>"
    "<h2>MQTT</h2>"
    "<label>Broker (ip:port or URL)</label>"
    "<input name='broker' required placeholder='mqtt://192.168.1.100'>"
    "<label>Username</label>"
    "<input name='mqtt_user' placeholder='(optional)'>"
    "<label>Password</label>"
    "<input name='mqtt_pass' type='password' placeholder='(optional)'>"
    "<button type='submit'>Save & Reboot</button>"
    "</form></div>"
    "<script>"
    "function scan(){"
    "document.getElementById('nets').innerHTML='Scanning...';"
    "fetch('/scan').then(r=>r.json()).then(d=>{"
    "let h='';"
    "d.forEach(n=>{"
    "h+='<div style=\"padding:5px;cursor:pointer;border-bottom:1px solid #333\"'"
    " onclick=\"document.getElementById(\\'ssid\\').value=\\''+n.ssid+'\\'\">'"
    "+n.ssid+' ('+n.rssi+'dBm, '+n.auth+')</div>'});"
    "document.getElementById('nets').innerHTML=h||'No networks found';"
    "}).catch(()=>{document.getElementById('nets').innerHTML='Scan failed'})}"
    "</script></body></html>";

static const char HTML_SAVED[] =
    "<!DOCTYPE html><html><head>"
    "<meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>SmartIOT</title>"
    "<style>body{font-family:sans-serif;background:#1a1a2e;color:#0f0;"
    "display:flex;align-items:center;justify-content:center;height:100vh}"
    ".msg{text-align:center;font-size:1.3em}"
    "</style></head><body>"
    "<div class='msg'>Settings saved!<br>Rebooting...</div>"
    "</body></html>";

// ==========================================
// URL decode helper
// ==========================================

static void url_decode(char *dst, const char *src, size_t dst_size)
{
    size_t di = 0;
    for (size_t si = 0; src[si] && di < dst_size - 1; si++) {
        if (src[si] == '%' && src[si+1] && src[si+2]) {
            char hex[3] = { src[si+1], src[si+2], 0 };
            dst[di++] = (char)strtol(hex, NULL, 16);
            si += 2;
        } else if (src[si] == '+') {
            dst[di++] = ' ';
        } else {
            dst[di++] = src[si];
        }
    }
    dst[di] = '\0';
}

static esp_err_t get_form_value(const char *body, const char *key, char *out, size_t out_size)
{
    char search[64];
    snprintf(search, sizeof(search), "%s=", key);
    size_t search_len = strlen(search);

    // Find key at start of body or after '&'
    const char *start = body;
    while ((start = strstr(start, search)) != NULL) {
        if (start == body || *(start - 1) == '&') break;
        start += search_len;
    }
    if (!start) {
        out[0] = '\0';
        return ESP_ERR_NOT_FOUND;
    }
    start += search_len;

    const char *end = strchr(start, '&');
    size_t len = end ? (size_t)(end - start) : strlen(start);

    char encoded[256];
    if (len >= sizeof(encoded)) len = sizeof(encoded) - 1;
    strncpy(encoded, start, len);
    encoded[len] = '\0';

    url_decode(out, encoded, out_size);
    return ESP_OK;
}

// ==========================================
// HTTP handlers
// ==========================================

static esp_err_t handler_root(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, HTML_PAGE, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

static esp_err_t handler_scan(httpd_req_t *req)
{
    // Scan for WiFi networks
    wifi_scan_config_t scan_cfg = { .show_hidden = false };
    esp_wifi_scan_start(&scan_cfg, true);

    uint16_t ap_count = 0;
    esp_wifi_scan_get_ap_num(&ap_count);
    if (ap_count > 20) ap_count = 20;

    wifi_ap_record_t *ap_list = malloc(ap_count * sizeof(wifi_ap_record_t));
    if (!ap_list) {
        httpd_resp_send(req, "[]", 2);
        return ESP_OK;
    }
    esp_wifi_scan_get_ap_records(&ap_count, ap_list);

    // Build JSON response
    char json[2048];
    int pos = 0;
    pos += snprintf(json + pos, sizeof(json) - pos, "[");

    for (int i = 0; i < ap_count; i++) {
        const char *auth;
        switch (ap_list[i].authmode) {
            case WIFI_AUTH_OPEN: auth = "Open"; break;
            case WIFI_AUTH_WPA_PSK: auth = "WPA"; break;
            case WIFI_AUTH_WPA2_PSK: auth = "WPA2"; break;
            case WIFI_AUTH_WPA_WPA2_PSK: auth = "WPA/2"; break;
            case WIFI_AUTH_WPA3_PSK: auth = "WPA3"; break;
            case WIFI_AUTH_WPA2_WPA3_PSK: auth = "WPA2/3"; break;
            default: auth = "?"; break;
        }
        // Escape SSID for JSON (replace " and \ with _)
        char safe_ssid[33];
        strncpy(safe_ssid, (char *)ap_list[i].ssid, sizeof(safe_ssid) - 1);
        safe_ssid[sizeof(safe_ssid) - 1] = '\0';
        for (char *p = safe_ssid; *p; p++) {
            if (*p == '"' || *p == '\\') *p = '_';
        }

        pos += snprintf(json + pos, sizeof(json) - pos,
            "%s{\"ssid\":\"%s\",\"rssi\":%d,\"auth\":\"%s\"}",
            i > 0 ? "," : "",
            safe_ssid, ap_list[i].rssi, auth);
    }
    pos += snprintf(json + pos, sizeof(json) - pos, "]");
    free(ap_list);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, json, pos);
    return ESP_OK;
}

static esp_err_t handler_save(httpd_req_t *req)
{
    char body[512];
    int len = httpd_req_recv(req, body, sizeof(body) - 1);
    if (len <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty body");
        return ESP_FAIL;
    }
    body[len] = '\0';

    char ssid[NVS_SSID_MAX];
    char wifi_pass[NVS_PASS_MAX];
    char broker[NVS_BROKER_MAX];
    char mqtt_user[NVS_MQTT_USER_MAX];
    char mqtt_pass[NVS_MQTT_PASS_MAX];

    // Parse form data
    get_form_value(body, "ssid", ssid, sizeof(ssid));
    get_form_value(body, "wifi_pass", wifi_pass, sizeof(wifi_pass));
    get_form_value(body, "broker", broker, sizeof(broker));
    get_form_value(body, "mqtt_user", mqtt_user, sizeof(mqtt_user));
    get_form_value(body, "mqtt_pass", mqtt_pass, sizeof(mqtt_pass));

    if (strlen(ssid) == 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "SSID required");
        return ESP_FAIL;
    }
    if (strlen(broker) == 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "MQTT broker required");
        return ESP_FAIL;
    }

    // Normalize broker URI: strip any partial prefix, ensure mqtt:// or mqtts://
    {
        const char *host = broker;
        bool use_tls = false;

        // Strip existing prefix variants: mqtts://, mqtt://, mqtts:/, mqtt:/, mqtts:, mqtt:
        if (strncmp(host, "mqtts://", 8) == 0) { host += 8; use_tls = true; }
        else if (strncmp(host, "mqtt://", 7) == 0) { host += 7; }
        else if (strncmp(host, "mqtts:/", 7) == 0) { host += 7; use_tls = true; }
        else if (strncmp(host, "mqtt:/", 6) == 0) { host += 6; }
        else if (strncmp(host, "mqtts:", 6) == 0) { host += 6; use_tls = true; }
        else if (strncmp(host, "mqtt:", 5) == 0) { host += 5; }

        char tmp[NVS_BROKER_MAX + 8];
        snprintf(tmp, sizeof(tmp), "%s://%s", use_tls ? "mqtts" : "mqtt", host);
        strncpy(broker, tmp, sizeof(broker) - 1);
        broker[sizeof(broker) - 1] = '\0';
    }

    ESP_LOGI(TAG, "Saving: SSID='%s', broker='%s', user='%s'", ssid, broker, mqtt_user);

    // Save to NVS
    nvs_config_set_wifi(ssid, wifi_pass);
    nvs_config_set_mqtt(broker, mqtt_user, mqtt_pass);

    // Send success page
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, HTML_SAVED, HTTPD_RESP_USE_STRLEN);

    // Reboot after 2 seconds
    vTaskDelay(pdMS_TO_TICKS(2000));
    esp_restart();

    return ESP_OK;
}

// Redirect all unknown URLs to root (captive portal behavior)
static esp_err_t handler_redirect(httpd_req_t *req)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

// ==========================================
// DNS server (redirect all queries to our IP)
// ==========================================

static void dns_server_task(void *arg)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(TAG, "DNS socket failed");
        vTaskDelete(NULL);
        return;
    }

    struct sockaddr_in server = {
        .sin_family = AF_INET,
        .sin_port = htons(53),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };

    if (bind(sock, (struct sockaddr *)&server, sizeof(server)) < 0) {
        ESP_LOGE(TAG, "DNS bind failed");
        close(sock);
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "DNS server started on port 53");

    uint8_t buf[512];
    struct sockaddr_in client;
    socklen_t client_len = sizeof(client);

    while (1) {
        int len = recvfrom(sock, buf, sizeof(buf), 0,
                           (struct sockaddr *)&client, &client_len);
        if (len < 12) continue;  // Too short for DNS

        // Build minimal DNS response: answer with 192.168.4.1
        buf[2] = 0x81; buf[3] = 0x80;  // Response, no error
        buf[6] = 0x00; buf[7] = 0x01;  // 1 answer

        // Append answer section: pointer to query name + A record
        uint8_t answer[] = {
            0xc0, 0x0c,             // Name pointer to query
            0x00, 0x01,             // Type A
            0x00, 0x01,             // Class IN
            0x00, 0x00, 0x00, 0x3c, // TTL 60s
            0x00, 0x04,             // Data length 4
            192, 168, 4, 1          // IP address
        };

        if (len + sizeof(answer) <= sizeof(buf)) {
            memcpy(buf + len, answer, sizeof(answer));
            sendto(sock, buf, len + sizeof(answer), 0,
                   (struct sockaddr *)&client, client_len);
        }
    }
}

// ==========================================
// SoftAP WiFi init
// ==========================================

static void wifi_init_ap(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    // Create AP + STA interfaces (STA needed for scan)
    esp_netif_create_default_wifi_ap();
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    wifi_config_t ap_config = {
        .ap = {
            .ssid = "SmartIOT-Setup",
            .ssid_len = 14,
            .channel = 1,
            .max_connection = 4,
            .authmode = WIFI_AUTH_OPEN,
        },
    };

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "AP started: SSID='SmartIOT-Setup', IP=192.168.4.1");
}

// ==========================================
// Public API
// ==========================================

void captive_portal_start(void)
{
    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, " SETUP MODE - Connect to SmartIOT-Setup");
    ESP_LOGI(TAG, " Open http://192.168.4.1");
    ESP_LOGI(TAG, "========================================");

    // Start AP
    wifi_init_ap();

    // Start DNS server (redirects all domains to us)
    xTaskCreate(dns_server_task, "dns", 4096, NULL, 5, NULL);

    // Start HTTP server
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.max_uri_handlers = 8;
    config.uri_match_fn = httpd_uri_match_wildcard;

    httpd_handle_t server = NULL;
    ESP_ERROR_CHECK(httpd_start(&server, &config));

    // Register handlers
    httpd_uri_t uri_root = { .uri = "/", .method = HTTP_GET, .handler = handler_root };
    httpd_uri_t uri_scan = { .uri = "/scan", .method = HTTP_GET, .handler = handler_scan };
    httpd_uri_t uri_save = { .uri = "/save", .method = HTTP_POST, .handler = handler_save };
    httpd_uri_t uri_any  = { .uri = "/*", .method = HTTP_GET, .handler = handler_redirect };

    httpd_register_uri_handler(server, &uri_root);
    httpd_register_uri_handler(server, &uri_scan);
    httpd_register_uri_handler(server, &uri_save);
    httpd_register_uri_handler(server, &uri_any);  // Catch-all redirect

    ESP_LOGI(TAG, "HTTP server started, waiting for configuration...");

    // Block forever — reboot happens in handler_save
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
