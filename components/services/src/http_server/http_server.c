#include "services/http_server/http_server.h"

#include <ctype.h>
#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_check.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "services/ota/ota.h"
#include "services/wifi_mgr/wifi_mgr.h"
#include "services/wifi_scan/wifi_scan.h"

static const char *TAG = "http_srv";

#define HTTP_SERVER_MAX_BODY       320
#define OTA_URL_MAX_LEN            192

/* 管理员 token 独立存放在自己的命名空间，避免 http 层直接读 WiFi 凭据 */
#define HTTP_NVS_NAMESPACE         "http_srv"
#define HTTP_NVS_KEY_TOKEN         "http_admin_token"

/* 全项目唯一 httpd 句柄：静态内部链接，禁止再用 extern 声明同名变量 */
static httpd_handle_t s_server = NULL;
/* 模式由 app 任务写、httpd 任务读，跨任务共享，用原子量保护 */
static atomic_int s_mode = HTTP_SERVER_MODE_ADMIN;
static char s_token[HTTP_SERVER_TOKEN_LEN + 1];

/*
 * 配网收尾宽限窗口：配网成功后 http 立刻转入 ADMIN（要求 token），
 * 但配网页此时仍在轮询 /wifi_status 等待"已连接"提示。为了让页面能拿到结果，
 * 切到 ADMIN 后的短时间内仍允许匿名只读 /wifi_status；敏感接口始终要 token。
 * 用 tick 截止时间表示，0 表示未开启。
 */
#define HTTP_STATUS_GRACE_MS 30000
static atomic_uint s_status_public_until;

/* 扫描状态：httpd 任务与 WiFi 事件任务跨上下文访问，用原子量保护 */
static atomic_bool s_scan_busy;

/*
 * 业务并发闸门：同一时刻只允许一个"提交配网"或"触发扫描"请求执行。
 * 注意：它约束的是业务并发数，与 httpd 的 max_open_sockets（连接上限）不同。
 */
static SemaphoreHandle_t s_api_lock;

static const char *PROVISIONING_PAGE =
    "<!doctype html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
    "<title>设备配网</title><style>"
    "*{box-sizing:border-box}body{margin:0;padding:24px;font-family:system-ui,-apple-system,'Segoe UI',sans-serif;background:#f1f4f9;color:#1f2937}"
    ".wrap{max-width:520px;margin:0 auto}.card{background:#fff;border-radius:14px;padding:20px;box-shadow:0 8px 24px rgba(15,23,42,.08);margin-bottom:16px}"
    "h1{font-size:20px;margin:0 0 8px}p{margin:6px 0;color:#475569;font-size:14px}"
    "label{display:block;font-size:13px;color:#475569;margin:12px 0 6px}"
    "input{width:100%;padding:10px 12px;border:1px solid #cbd5e1;border-radius:8px;font-size:14px}"
    "button{margin-top:14px;width:100%;padding:11px;border:0;border-radius:8px;background:#2563eb;color:#fff;font-size:15px}"
    "button.ghost{background:#e2e8f0;color:#1f2937;margin-top:8px}"
    ".ap{padding:8px 10px;border:1px solid #e2e8f0;border-radius:8px;margin-top:6px;font-size:13px;cursor:pointer}"
    ".ap:hover{border-color:#2563eb}#aps{max-height:180px;overflow:auto;margin-top:8px}"
    "#msg{font-size:13px;color:#0f766e;margin-top:10px;min-height:18px}"
    "</style></head><body><div class=\"wrap\">"
    "<div class=\"card\"><h1>设备配网</h1><p id=\"status\">读取状态...</p></div>"
    "<div class=\"card\"><label>WiFi 名称（SSID）</label><input id=\"ssid\" maxlength=\"32\" autocomplete=\"off\">"
    "<button class=\"ghost\" id=\"scan\" onclick=\"scan()\">扫描附近 WiFi</button><div id=\"aps\"></div>"
    "<label>密码（开放网络留空）</label><input id=\"pwd\" type=\"password\" maxlength=\"64\">"
    "<button id=\"btn\" onclick=\"submit()\">连接</button><div id=\"msg\"></div></div>"
    "<div class=\"card\"><label>管理员 Token（工厂重置需要，见串口日志）</label>"
    "<input id=\"token\" autocomplete=\"off\"><button class=\"ghost\" onclick=\"reset()\">工厂重置</button></div>"
    "<script>"
    "const $=id=>document.getElementById(id);"
    "let watching=false;"
    "function setMsg(t,ok){const m=$('msg');m.textContent=t;"
    "m.style.color=ok===true?'#15803d':(ok===false?'#b91c1c':'#b45309');}"
    "async function getStatus(){const r=await fetch('/wifi_status');return await r.json();}"
    "function statusText(s){return s.connected?('已连接 '+s.ssid+'   IP '+s.ip+'   RSSI '+s.rssi+' dBm'):('未连接（'+s.state+'）');}"
    "async function refresh(){try{$('status').textContent=statusText(await getStatus());}catch(e){}}"
    "async function scan(){$('scan').textContent='扫描中...';"
    "const r=await fetch('/scan',{method:'POST'});if(r.status!==202&&r.status!==409){$('scan').textContent='重新扫描';return;}"
    "for(let i=0;i<40;i++){await new Promise(d=>setTimeout(d,500));const q=await fetch('/scan/result');"
    "if(q.status===202)continue;const s=await q.json();render(s.aps);break;}"
    "$('scan').textContent='重新扫描';}"
    "function render(aps){const box=$('aps');box.innerHTML='';"
    "if(!aps||!aps.length){box.textContent='未扫描到 AP';return;}"
    "aps.forEach(a=>{const d=document.createElement('div');d.className='ap';"
    "d.textContent=a.ssid+'   '+a.rssi+' dBm';d.onclick=()=>{$('ssid').value=a.ssid;};box.appendChild(d);});}"
    "function reasonText(r){switch(r){"
    "case 15:case 204:return 'WiFi 密码错误或加密方式不匹配（错误码 '+r+'）';"
    "case 202:return '认证失败，WiFi 密码很可能已被修改（错误码 202）';"
    "case 201:return '未找到该 WiFi，请确认名称与信号覆盖（错误码 201）';"
    "case 205:return '路由器拒绝连接，请稍后重试（错误码 205）';"
    "case 211:return '路由器加密方式与设备不兼容（错误码 211）';"
    "case 1:return '连接失败，请检查 WiFi 名称与密码';"
    "default:return '连接失败（错误码 '+r+'）';}}"
    "function credentialReason(r){return r===15||r===202||r===204||r===211;}"
    "async function submit(){if(watching)return;"
    "const ssid=$('ssid').value.trim();if(!ssid){setMsg('请输入 WiFi 名称',false);return;}"
    "watching=true;$('btn').disabled=true;setMsg('正在连接...',null);"
    "let base=0;try{base=(await getStatus()).attempt|0;}catch(e){}"
    "const body=new URLSearchParams({ssid:ssid,password:$('pwd').value});"
    "try{const r=await fetch('/wifi_config',{method:'POST',body});"
    "if(r.status!==200){setMsg('提交失败：HTTP '+r.status,false);watching=false;$('btn').disabled=false;return;}}"
    "catch(e){setMsg('提交失败：网络异常',false);watching=false;$('btn').disabled=false;return;}"
    "watch(base);}"
    "async function watch(base){let last=0;"
    "for(let i=0;i<70;i++){await new Promise(d=>setTimeout(d,500));let s;"
    "try{s=await getStatus();}catch(e){continue;}"
    "last=s.last_error|0;"
    "if(s.connected){$('status').textContent=statusText(s);"
    "setMsg('连接成功：'+s.ssid+'   IP '+s.ip,true);watching=false;$('btn').disabled=false;return;}"
    "if((s.attempt|0)>base&&s.state==='ap_config'){"
    "setMsg('连接失败：'+reasonText(last),false);watching=false;$('btn').disabled=false;return;}"
    "if((s.attempt|0)>base&&credentialReason(last)){"
    "setMsg('连接失败：'+reasonText(last)+'，正在重试...',null);}"
    "else{setMsg('正在连接...',null);}}"
    "let s=null;try{s=await getStatus();}catch(e){}"
    "if(s&&s.connected){$('status').textContent=statusText(s);"
    "setMsg('连接成功：'+s.ssid+'   IP '+s.ip,true);}"
    "else if(last){setMsg('暂未连接成功：'+reasonText(last)+'，设备会继续重试，可检查后重新提交',false);}"
    "else{setMsg('连接超时：请确认 WiFi 名称与密码正确、信号强度足够',false);}"
    "watching=false;$('btn').disabled=false;}"
    "async function reset(){const r=await fetch('/factory_reset',{method:'POST',headers:{'Authorization':'Bearer '+$('token').value}});"
    "$('msg').textContent=r.status===200?'已重置，设备将重新进入配网':('失败：HTTP '+r.status);}"
    "refresh();setInterval(refresh,3000);"
    "</script></div></body></html>";

/* ---------------- 通用工具 ---------------- */

static bool token_equal(const char *a, const char *b)
{
    size_t la = strlen(a);
    size_t lb = strlen(b);
    if (la != lb) {
        return false;
    }
    unsigned char diff = 0;
    for (size_t i = 0; i < la; i++) {
        diff |= (unsigned char)(a[i] ^ b[i]);
    }
    return diff == 0;
}

/* 生成 16 字节（32 个十六进制字符）随机 token 到内存 */
static void generate_token_ram(void)
{
    uint32_t r[4];
    for (size_t i = 0; i < 4; i++) {
        r[i] = esp_random();
    }
    snprintf(s_token, sizeof s_token,
             "%08" PRIx32 "%08" PRIx32 "%08" PRIx32 "%08" PRIx32,
             r[0], r[1], r[2], r[3]);
}

/**
 * @brief 读取管理员 token；首次启动生成并写入 NVS（key: http_admin_token）
 *
 * 只在"首次生成"时打印一次串口，之后仅从 NVS 读取，避免每次上电泄露。
 */
static void load_or_create_token(void)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(HTTP_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        generate_token_ram();
        ESP_LOGE(TAG, "nvs_open failed (%s), temporary admin token: %s",
                 esp_err_to_name(err), s_token);
        return;
    }

    size_t len = sizeof s_token;
    err = nvs_get_str(handle, HTTP_NVS_KEY_TOKEN, s_token, &len);
    if (err == ESP_OK && strlen(s_token) == HTTP_SERVER_TOKEN_LEN) {
        nvs_close(handle);
        ESP_LOGI(TAG, "admin token loaded from NVS (printed at first boot)");
        return;
    }

    generate_token_ram();
    err = nvs_set_str(handle, HTTP_NVS_KEY_TOKEN, s_token);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err == ESP_OK) {
        ESP_LOGW(TAG, "first boot: admin bearer token = %s (stored in NVS)", s_token);
    } else {
        ESP_LOGE(TAG, "persist admin token failed: %s", esp_err_to_name(err));
    }
}

static void json_escape(char *dst, size_t cap, const char *src)
{
    size_t out = 0;
    if (cap == 0) {
        return;
    }
    for (size_t i = 0; src != NULL && src[i] != '\0'; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '"' || c == '\\') {
            if (out + 2 >= cap) {
                break;
            }
            dst[out++] = '\\';
            dst[out++] = (char)c;
        } else if (c < 0x20) {
            if (out + 7 >= cap) {
                break;
            }
            out += (size_t)snprintf(dst + out, cap - out, "\\u%04x", c);
        } else {
            if (out + 1 >= cap) {
                break;
            }
            dst[out++] = (char)c;
        }
    }
    dst[out] = '\0';
}

static bool auth_ok(httpd_req_t *req)
{
    char hdr[HTTP_SERVER_TOKEN_LEN + 16];
    if (httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof hdr) != ESP_OK) {
        return false;
    }
    if (strncmp(hdr, "Bearer ", 7) != 0) {
        return false;
    }
    return token_equal(hdr + 7, s_token);
}

/* AP 配网阶段允许匿名访问的接口：页面本身、状态、扫描与提交 */
static bool uri_public_in_ap(const char *uri)
{
    return (strcmp(uri, "/") == 0) ||
           (strcmp(uri, "/wifi_status") == 0) ||
           (strcmp(uri, "/wifi_config") == 0) ||
           (strcmp(uri, "/scan") == 0) ||
           (strcmp(uri, "/scan/result") == 0);
}

/* 开启配网收尾宽限窗口（仅由 app 任务在 PROVISIONING→ADMIN 时调用） */
static void status_public_arm(void)
{
    atomic_store(&s_status_public_until,
                 (unsigned)xTaskGetTickCount() +
                     (unsigned)pdMS_TO_TICKS(HTTP_STATUS_GRACE_MS));
}

/* 宽限窗口是否仍有效（tick 回绕用有符号差值判断） */
static bool status_public_now(void)
{
    unsigned until = atomic_load(&s_status_public_until);
    if (until == 0) {
        return false;
    }
    return (int32_t)((unsigned)xTaskGetTickCount() - until) < 0;
}

/**
 * @brief 统一鉴权中间函数
 *
 * - AP 配网阶段：页面/状态/扫描/提交匿名放行；
 *   /factory_reset、/api/ota 仍必须携带有效 token。
 * - STA 工作阶段：所有接口都必须携带 Authorization: Bearer <token>。
 *
 * @return true 放行；false 已回 401，调用方直接 return ESP_OK
 */
static bool http_check_auth(httpd_req_t *req)
{
    bool ap_mode =
        ((http_server_mode_t)atomic_load(&s_mode) == HTTP_SERVER_MODE_PROVISIONING);

    if (ap_mode && uri_public_in_ap(req->uri)) {
        return true;
    }
    /* 配网成功后的收尾窗口：只放行只读状态，重置/OTA 等敏感接口仍需 token */
    if (!ap_mode && status_public_now() && strcmp(req->uri, "/wifi_status") == 0) {
        return true;
    }
    if (auth_ok(req)) {
        return true;
    }

    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_hdr(req, "WWW-Authenticate", "Bearer");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"error\":\"unauthorized\"}");
    return false;
}

/* 业务并发闸门：1000ms 内拿不到锁即明确返回 Busy */
static bool api_lock_acquire(void)
{
    if (s_api_lock == NULL) {
        return true;
    }
    return xSemaphoreTake(s_api_lock, pdMS_TO_TICKS(1000)) == pdTRUE;
}

static void api_lock_release(void)
{
    if (s_api_lock != NULL) {
        xSemaphoreGive(s_api_lock);
    }
}

static esp_err_t send_busy(httpd_req_t *req)
{
    httpd_resp_set_status(req, "503 Service Unavailable");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"error\":\"busy\"}");
    return ESP_OK;
}

static int recv_body(httpd_req_t *req, char *buf, size_t cap)
{
    if (req->content_len >= cap) {
        return -1;
    }
    size_t received = 0;
    int retry = 0;
    while (received < req->content_len) {
        int r = httpd_req_recv(req, buf + received, req->content_len - received);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            if (++retry > 3) {
                return -1;
            }
            continue;
        }
        if (r <= 0) {
            return -1;
        }
        received += (size_t)r;
    }
    buf[received] = '\0';
    return (int)received;
}

static bool form_get(const char *body, const char *key, char *out, size_t cap)
{
    size_t key_len = strlen(key);
    const char *p = body;

    if (cap == 0) {
        return false;
    }
    out[0] = '\0';

    while (p != NULL && *p != '\0') {
        const char *eq = strchr(p, '=');
        if (eq == NULL) {
            break;
        }
        bool match = ((size_t)(eq - p) == key_len) &&
                     (strncmp(p, key, key_len) == 0);
        const char *val = eq + 1;
        const char *amp = strchr(val, '&');
        size_t val_len = (amp != NULL) ? (size_t)(amp - val) : strlen(val);

        if (match) {
            size_t o = 0;
            for (size_t i = 0; i < val_len && o + 1 < cap; i++) {
                char c = val[i];
                if (c == '+') {
                    out[o++] = ' ';
                } else if (c == '%' && i + 2 < val_len &&
                           isxdigit((unsigned char)val[i + 1]) &&
                           isxdigit((unsigned char)val[i + 2])) {
                    char hex[3] = { val[i + 1], val[i + 2], '\0' };
                    out[o++] = (char)strtol(hex, NULL, 16);
                    i += 2;
                } else {
                    out[o++] = c;
                }
            }
            out[o] = '\0';
            return true;
        }
        if (amp == NULL) {
            break;
        }
        p = amp + 1;
    }
    return false;
}

static const char *state_str(wifi_mgr_state_t state)
{
    switch (state) {
    case WIFI_MGR_STATE_CONNECTING: return "connecting";
    case WIFI_MGR_STATE_CONNECTED:  return "connected";
    case WIFI_MGR_STATE_AP_CONFIG:  return "ap_config";
    default:                        return "idle";
    }
}

static const char *ap_reason_str(uint8_t reason)
{
    switch (reason) {
    case WIFI_MGR_AP_TRIGGER_LONG_PRESS:    return "long_press";
    case WIFI_MGR_AP_TRIGGER_AUTH_FAIL:     return "auth_fail";
    case WIFI_MGR_AP_TRIGGER_FACTORY_RESET: return "factory_reset";
    default:                                return "none";
    }
}

/* ---------------- handlers ---------------- */

static esp_err_t root_handler(httpd_req_t *req)
{
    if (!http_check_auth(req)) {
        return ESP_OK;
    }
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, PROVISIONING_PAGE, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t wifi_status_handler(httpd_req_t *req)
{
    if (!http_check_auth(req)) {
        return ESP_OK;
    }

    wifi_mgr_status_t st;
    if (wifi_mgr_get_status(&st) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "status unavailable");
        return ESP_OK;
    }

    char ssid[96];
    json_escape(ssid, sizeof ssid, st.ssid);

    char body[448];
    snprintf(body, sizeof body,
             "{\"connected\":%s,\"state\":\"%s\",\"ssid\":\"%s\",\"ip\":\"%s\","
             "\"rssi\":%d,\"last_error\":%u,\"auth_fail_count\":%u,"
             "\"last_ap_enter_reason\":\"%s\",\"attempt\":%" PRIu32 ","
             "\"ap_mode_policy\":\"%s\",\"nvs_has_config\":%s,\"mode\":\"%s\"}",
             st.connected ? "true" : "false", state_str(st.state), ssid, st.ip,
             (int)st.rssi, (unsigned)st.last_reason, (unsigned)st.auth_fail_count,
             ap_reason_str(st.last_ap_enter_reason), st.attempt,
             wifi_mgr_ap_policy_str(),
             st.nvs_has_config ? "true" : "false",
             ((http_server_mode_t)atomic_load(&s_mode) ==
              HTTP_SERVER_MODE_PROVISIONING) ? "provisioning" : "admin");

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, body);
}

static esp_err_t wifi_config_handler(httpd_req_t *req)
{
    if (!http_check_auth(req)) {
        return ESP_OK;
    }
    /* 并发保护：同一时刻只允许一个"提交配网"执行，其余明确返回 Busy */
    if (!api_lock_acquire()) {
        return send_busy(req);
    }

    char body[HTTP_SERVER_MAX_BODY];
    if (recv_body(req, body, sizeof body) < 0) {
        api_lock_release();
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid body");
        return ESP_OK;
    }

    /* 配网页使用 application/x-www-form-urlencoded，避免引入 JSON 解析依赖 */
    char ssid[WIFI_MGR_SSID_MAX_LEN + 1];
    char password[WIFI_MGR_PASSWORD_MAX_LEN + 1];
    if (!form_get(body, "ssid", ssid, sizeof ssid) || ssid[0] == '\0') {
        api_lock_release();
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "ssid required");
        return ESP_OK;
    }
    bool has_pwd = form_get(body, "password", password, sizeof password);
    esp_err_t err = wifi_mgr_connect(ssid, has_pwd ? password : NULL);
    api_lock_release();

    httpd_resp_set_type(req, "application/json");
    if (err == ESP_ERR_INVALID_ARG) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"error\":\"invalid ssid/password length\"}");
    }
    if (err != ESP_OK) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "{\"error\":\"busy\"}");
    }
    return httpd_resp_sendstr(req, "{\"status\":\"connecting\"}");
}

/* 扫描完成回调运行在 WiFi 事件任务：只清标志，禁止阻塞 */
static void on_scan_done(esp_err_t result, size_t count, void *ctx)
{
    (void)ctx;
    atomic_store(&s_scan_busy, false);
    ESP_LOGI(TAG, "scan done: %s, %u ap", esp_err_to_name(result), (unsigned)count);
}

static esp_err_t scan_handler(httpd_req_t *req)
{
    if (!http_check_auth(req)) {
        return ESP_OK;
    }
    /* 并发保护：多台手机同时点"扫描"时只放行一个 */
    if (!api_lock_acquire()) {
        return send_busy(req);
    }
    if (atomic_load(&s_scan_busy)) {
        api_lock_release();
        httpd_resp_set_status(req, "409 Conflict");
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"status\":\"scanning\"}");
    }

    atomic_store(&s_scan_busy, true);
    esp_err_t err = wifi_scan_start_async(on_scan_done, NULL);
    api_lock_release();

    if (err != ESP_OK) {
        atomic_store(&s_scan_busy, false);
        if (err == ESP_ERR_INVALID_STATE) {
            httpd_resp_set_status(req, "409 Conflict");
            httpd_resp_set_type(req, "application/json");
            return httpd_resp_sendstr(req, "{\"status\":\"scanning\"}");
        }
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "scan start failed");
        return ESP_OK;
    }

    httpd_resp_set_status(req, "202 Accepted");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"status\":\"scanning\"}");
}

static esp_err_t scan_result_handler(httpd_req_t *req)
{
    if (!http_check_auth(req)) {
        return ESP_OK;
    }
    if (atomic_load(&s_scan_busy)) {
        httpd_resp_set_status(req, "202 Accepted");
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"status\":\"scanning\"}");
    }

    wifi_scan_ap_t aps[WIFI_SCAN_MAX_RESULTS];
    size_t count = 0;
    esp_err_t err = wifi_scan_get_results(aps, WIFI_SCAN_MAX_RESULTS, &count);
    if (err != ESP_OK) {
        httpd_resp_set_status(req, "202 Accepted");
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"status\":\"scanning\"}");
    }

    char item[160];
    char ssid[96];
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr_chunk(req, "{\"aps\":[");
    for (size_t i = 0; i < count; i++) {
        json_escape(ssid, sizeof ssid, aps[i].ssid);
        int n = snprintf(item, sizeof item,
                         "%s{\"ssid\":\"%s\",\"rssi\":%d,\"ch\":%u,\"auth\":%u}",
                         i ? "," : "", ssid, (int)aps[i].rssi,
                         (unsigned)aps[i].channel, (unsigned)aps[i].authmode);
        if (n > 0) {
            httpd_resp_send_chunk(req, item, n);
        }
    }
    httpd_resp_sendstr_chunk(req, "]}");
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t factory_reset_handler(httpd_req_t *req)
{
    /* 敏感操作：AP/STA 两种模式下都必须携带有效 token */
    if (!http_check_auth(req)) {
        return ESP_OK;
    }

    /* 入队成功即可回包；清配置 + 重启配网由 wifi_mgr worker 异步执行 */
    esp_err_t err = wifi_mgr_factory_reset();
    httpd_resp_set_type(req, "application/json");
    if (err != ESP_OK) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "{\"error\":\"busy\"}");
    }
    return httpd_resp_sendstr(req, "{\"status\":\"resetting\"}");
}

typedef struct {
    char url[OTA_URL_MAX_LEN];
} ota_request_t;

static void ota_task(void *arg)
{
    ota_request_t *request = arg;
    esp_err_t err = ota_start(request->url);
    ESP_LOGI(TAG, "ota_start(%s) => %s", request->url, esp_err_to_name(err));
    free(request);
    vTaskDelete(NULL);
}

static esp_err_t ota_handler(httpd_req_t *req)
{
    /* 敏感操作：AP/STA 两种模式下都必须携带有效 token */
    if (!http_check_auth(req)) {
        return ESP_OK;
    }

    char body[HTTP_SERVER_MAX_BODY];
    if (recv_body(req, body, sizeof body) < 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid body");
        return ESP_OK;
    }

    char url[OTA_URL_MAX_LEN];
    if (!form_get(body, "url", url, sizeof url) || url[0] == '\0') {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid url");
        return ESP_OK;
    }

    ota_request_t *request = calloc(1, sizeof *request);
    if (request == NULL) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no mem");
        return ESP_OK;
    }
    strcpy(request->url, url);

    if (xTaskCreate(ota_task, "ota", 4096, request, 5, NULL) != pdPASS) {
        free(request);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "task create failed");
        return ESP_OK;
    }

    httpd_resp_set_status(req, "202 Accepted");
    httpd_resp_set_type(req, "application/json");
    /* TODO: 接入现有 ota_start 的升级进度上报（当前仅触发） */
    return httpd_resp_sendstr(req, "{\"status\":\"started\"}");
}

/* ---------------- 启停 ---------------- */

static const httpd_uri_t s_uris[] = {
    { .uri = "/",              .method = HTTP_GET,  .handler = root_handler },
    { .uri = "/wifi_status",   .method = HTTP_GET,  .handler = wifi_status_handler },
    { .uri = "/wifi_config",   .method = HTTP_POST, .handler = wifi_config_handler },
    { .uri = "/scan",          .method = HTTP_POST, .handler = scan_handler },
    { .uri = "/scan/result",   .method = HTTP_GET,  .handler = scan_result_handler },
    { .uri = "/factory_reset", .method = HTTP_POST, .handler = factory_reset_handler },
    { .uri = "/api/ota",       .method = HTTP_POST, .handler = ota_handler },
};

esp_err_t http_server_start(http_server_mode_t mode)
{
    if (s_server != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    atomic_store(&s_mode, mode);
    atomic_store(&s_status_public_until, 0);
    load_or_create_token();

    if (s_api_lock == NULL) {
        s_api_lock = xSemaphoreCreateMutex();
        if (s_api_lock == NULL) {
            ESP_LOGE(TAG, "create api mutex failed");
            return ESP_ERR_NO_MEM;
        }
    }

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = sizeof s_uris / sizeof s_uris[0];
    cfg.lru_purge_enable = true;
    /*
     * max_open_sockets 是"同时保持的 TCP 连接/套接字上限"（含浏览器预连接），
     * 不是业务并发数；业务并发由 s_api_lock 串行化（拿不到锁返回 503 busy）。
     */
    cfg.max_open_sockets = 7;

    ESP_RETURN_ON_ERROR(httpd_start(&s_server, &cfg), TAG, "httpd_start failed");

    for (size_t i = 0; i < sizeof s_uris / sizeof s_uris[0]; i++) {
        esp_err_t err = httpd_register_uri_handler(s_server, &s_uris[i]);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "register %s failed: %s", s_uris[i].uri,
                     esp_err_to_name(err));
            (void)httpd_stop(s_server);
            s_server = NULL;
            return err;
        }
    }

    ESP_LOGI(TAG, "http server started (%s)",
             mode == HTTP_SERVER_MODE_PROVISIONING ? "provisioning" : "admin");
    return ESP_OK;
}

esp_err_t http_server_stop(void)
{
    if (s_server == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = httpd_stop(s_server);
    s_server = NULL;
    return err;
}

esp_err_t http_server_set_mode(http_server_mode_t mode)
{
    http_server_mode_t prev = (http_server_mode_t)atomic_load(&s_mode);
    atomic_store(&s_mode, mode);

    /* 配网结束转入 STA 管理：给配网页留一个只读窗口，避免立刻 401 卡在"正在连接" */
    if (prev == HTTP_SERVER_MODE_PROVISIONING && mode == HTTP_SERVER_MODE_ADMIN) {
        status_public_arm();
    }
    return ESP_OK;
}

esp_err_t http_server_get_token(char out[HTTP_SERVER_TOKEN_LEN + 1])
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memcpy(out, s_token, sizeof s_token);
    return ESP_OK;
}
