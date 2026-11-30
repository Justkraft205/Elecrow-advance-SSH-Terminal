#include "bsp_illuminate.h"
#include "esp_hosted.h"
#include "lvgl.h"
#include "bsp_i2c.h"
#include "bsp_display.h"
#include "esp_ldo_regulator.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include "freertos/event_groups.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "nvs_flash.h"
#include <stdio.h>
#include <stdbool.h>
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include "nvs.h"
#include <stdlib.h>
#include "funktionen_lvgl.h"
#include "ssh.h"
#define TASK_FINISH_BIT BIT0
EventGroupHandle_t xEventGroup = NULL;
lv_obj_t *active_field = NULL;
LV_FONT_DECLARE(lv_font_unscii_8);
lv_obj_t *label_button[100];
lv_obj_t *label;
lv_obj_t *keyboard_container;
static bool wifi_initialized = false;
static bool wifi_started = false;
extern lv_obj_t *input_button[20];
char WIFI_SSID[100] = "";
char WIFI_PASS[100] = "";
char SSH_USER[100] = "";
char SSH_PASSWORD[100] = "";
char SSH_HOSTNAME[100] = "";
char hostname_befehl[140];
int Backlight = 0;
char ip[32];
char SERVER_IP[16] = "";
static int s_retry_num = 0;
char ansi[60] = "";
int shift = 0;
int wselect = 0;

#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT      BIT1
#define MAXIMUM_RETRY      5

static EventGroupHandle_t s_wifi_event_group;
void ssh_task(void *pvParameters);
void senden(const char *befehl);
void create_keyboard(int check, int shift2);
static void wificonnection();

static char text[100] = "";
static char callback[20] = "";
static const char *TAG = "ESP32";
static EventGroupHandle_t wifi_events;
static bool wifi_task_started = false;

void activ_text(lv_event_t *e){
    active_field = lv_event_get_user_data(e);
    lv_label_set_text(active_field, "");}

/* WLAN-Daten speichern */
static void save_wifi(void){
    nvs_handle_t nvs;
    if (nvs_open("wifi", NVS_READWRITE, &nvs) != ESP_OK)
    return;
    nvs_set_str(nvs, "ssid", WIFI_SSID);
    nvs_set_str(nvs, "pass", WIFI_PASS);
    nvs_set_str(nvs, "ssh_user", SSH_USER);
    nvs_set_str(nvs, "ssh_pass", SSH_PASSWORD);
    nvs_set_str(nvs, "ssh_ip", SERVER_IP);
    nvs_commit(nvs);
    nvs_close(nvs);
}

/* WLAN-Daten laden */
static bool load_wifi(int select){
    nvs_handle_t nvs;
    if (nvs_open("wifi", NVS_READONLY, &nvs) != ESP_OK){;return false;}
    size_t ssid_len = sizeof(WIFI_SSID);
    size_t pass_len = sizeof(WIFI_PASS);
    esp_err_t err1 = nvs_get_str(nvs, "ssid", WIFI_SSID, &ssid_len);
    esp_err_t err2 = nvs_get_str(nvs, "pass", WIFI_PASS, &pass_len);
    if (select == 1){
        size_t suser_len = sizeof(SSH_USER);
        size_t spass_len = sizeof(SSH_PASSWORD);
        size_t sip_len = sizeof(SERVER_IP);
        esp_err_t err3 = nvs_get_str(nvs, "ssh_user", SSH_USER, &suser_len);
        esp_err_t err4 = nvs_get_str(nvs, "ssh_pass", SSH_PASSWORD, &spass_len);
        esp_err_t err5 = nvs_get_str(nvs, "ssh_ip", SERVER_IP, &sip_len);
        ESP_LOGI(TAG, "SSH USer laden: %s", esp_err_to_name(err3));
        ESP_LOGI(TAG, "SSH IP laden: %s", esp_err_to_name(err5));
        ESP_LOGI(TAG, "SSH Passwort laden: %s", esp_err_to_name(err4));}
    ESP_LOGI(TAG, "wurden geladen");
    nvs_close(nvs);
    return err1 == ESP_OK && err2 == ESP_OK;
}

static void event_handler(void *arg,esp_event_base_t event_base,int32_t event_id,void *event_data){
    if (event_base == WIFI_EVENT &&
        event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT &&event_id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_retry_num < MAXIMUM_RETRY) {
            esp_wifi_connect();
            s_retry_num++;
        } else {
            xEventGroupSetBits(s_wifi_event_group,WIFI_FAIL_BIT);
        }
    } else if (event_base == IP_EVENT &&event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = event_data;
        ESP_LOGI(TAG, "IP-Adresse: " IPSTR,IP2STR(&event->ip_info.ip));
        snprintf(ip, sizeof(ip), IPSTR, IP2STR(&event->ip_info.ip));
        logkonsole("Meine IP:","0");
        chkonsole(ip);
        s_retry_num = 0;
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }}

static int wifi_init_sta(void){
    if (s_wifi_event_group == NULL) {
        s_wifi_event_group = xEventGroupCreate();}
    if (!wifi_initialized) {
        ESP_ERROR_CHECK(esp_netif_init());
        esp_err_t err = esp_event_loop_create_default();
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            return 0;
        }
        esp_netif_create_default_wifi_sta();
        wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
        ESP_ERROR_CHECK(esp_wifi_init(&cfg));
        ESP_ERROR_CHECK(esp_event_handler_register(
            WIFI_EVENT, ESP_EVENT_ANY_ID, &event_handler, NULL));
        ESP_ERROR_CHECK(esp_event_handler_register(
            IP_EVENT, IP_EVENT_STA_GOT_IP, &event_handler, NULL));
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        wifi_initialized = true;
    }
    // Alte Ereignisse löschen
    xEventGroupClearBits( s_wifi_event_group,WIFI_CONNECTED_BIT | WIFI_FAIL_BIT);
    // Neue Zugangsdaten übernehmen
    wifi_config_t wifi_config = {
        .sta = {
            .threshold.authmode = WIFI_AUTH_WPA2_PSK,
            .pmf_cfg = {
                .capable = true,
                .required = false
            }
        }
    };
    strncpy((char *)wifi_config.sta.ssid,WIFI_SSID, sizeof(wifi_config.sta.ssid) - 1);
    strncpy((char *)wifi_config.sta.password, WIFI_PASS, sizeof(wifi_config.sta.password) - 1);
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    // WLAN nur einmal starten
    if (!wifi_started) {
        ESP_ERROR_CHECK(esp_wifi_start());
        wifi_started = true;
    } else {
        ESP_ERROR_CHECK(esp_wifi_connect());
    }
    // Auf Verbindung warten
    EventBits_t bits = xEventGroupWaitBits(
        s_wifi_event_group,
        WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
        pdFALSE,
        pdFALSE,
        portMAX_DELAY
    );
    if (bits & WIFI_CONNECTED_BIT) {
        ESP_LOGI(TAG, "WLAN verbunden");
        return 1;}
    logkonsole("WLAN-Verbindung fehlgeschlagen!", "0");
    logkonsole("Erneute Eingabe:", "0");
    wselect = 1;
    return 0;
}

void remove_ansi(char *str){
   /* for (int i = 0; str[i] != '\0' && i < 100; i++) {
   ESP_LOGE("SSH", "Zeichen %d: 0x%02X",
             i, (unsigned char)str[i]);
    }*/
    ESP_LOGE("SSH", "Remove ansi gestartet mit: %s", str);
    bool erkanten = false;
    ansi[0] = '\0';
    int j = 0;
    for (int i = 0; str[i] != '\0'; i++) {
        if ((unsigned char)str[i] == 0x1B && str[i + 1] == '[') {
            ESP_LOGE("SSH", "Klammer erkannt");
            if (erkanten) {
                strcat(ansi, ";");
            }else {
                erkanten = true;
            }}
        if (str[i] == 'm' || str[i] == '\a' || str[i] == '\x07') {
            ESP_LOGE("SSH", "m oder steuerzeichen erkant");
            if (erkanten){
            erkanten = false;
            continue;}}
        if (str[i] == 'l' && str[i + 1] == 'C' && erkanten) {
                ESP_LOGE("SSH", "1 +C oder steuerzeichen erkant");
                if (erkanten){
                erkanten = false;
                continue;}}
         if (str[i] == 'l' && erkanten) {
                ESP_LOGE("SSH", "1 +C oder steuerzeichen erkant");
                if (erkanten){
                erkanten = false;
                continue;}}
        if (erkanten) {
            if (str[i] != '[') {
                int len = strlen(ansi);
                ansi[len] = str[i];
                ansi[len + 1] = '\0';
            }
        }else {
            if (str[i] != '[' && !erkanten) {
                str[j] = str[i];
                j++;
            }
        }
    }
    str[j] = '\0';
}

void ssh_shell_task(void *pvParameters){
    ESP_LOGE("SSH", "gesatrtet");
    char buffer[256];
    char line[512];
    int pos = 0;
    while (1) {
        int rc = ssh_shell_read(buffer, sizeof(buffer));
        if (rc > 0) {
            for (int i = 0; i < rc; i++) {
                char c = buffer[i];
                if (c == '\r')
                    continue;
  if (c == '\n') {
    line[pos] = '\0';
    remove_ansi(line);
    ESP_LOGE("SSH", "Nach remove ansi: %s", line);
    if (lvgl_port_lock(-1)) {
        logkonsole(line, ansi);
        lvgl_port_unlock();
    }
    pos = 0;
}
else if (pos < sizeof(line) - 1) {
    line[pos++] = c;
}
                else if (pos < sizeof(line) - 1) {

                    line[pos++] = c;
                }
            }
        }
        else if (rc < 0) {
            ESP_LOGE("SSH", "Shell beendet");
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(30));
    }
    vTaskDelete(NULL);
}

/* Touch für LVGL */
static void touch_read_cb(lv_indev_t *indev,lv_indev_data_t *data){
    uint16_t x, y;
    bool pressed;
    if (touch_read() == ESP_OK) {
        get_coor(&x, &y, &pressed);
        data->point.x = x;
        data->point.y = y;
        if (pressed) {data->state = LV_INDEV_STATE_PRESSED;
        } else { data->state = LV_INDEV_STATE_RELEASED;}
    } else {data->state = LV_INDEV_STATE_RELEASED;}}

static void wificonnection(){
    char inhalt[256];
    if (lvgl_port_lock(-1)) {
        strncpy(inhalt, lv_label_get_text(active_field), sizeof(inhalt) - 1);
        inhalt[sizeof(inhalt) - 1] = '\0';
        lv_label_set_text(active_field, "");
        strcpy(text, "");
        lvgl_port_unlock();
    } else {ESP_LOGE(TAG, "LVGL Lock fehlgeschlagen!");}
        if (strcmp(inhalt, "CLOSE") == 0){ssh_close2();}
        if (strcmp(inhalt, "BG") == 0){
        Backlight = 2;
        return;}
        if (Backlight == 2){
            Backlight = atoi(inhalt);
            set_lcd_blight(Backlight);
            return;}
        if (strcmp(inhalt, "LOAD") == 0){
                if (load_wifi(1)) {
                wifi_init_sta();
                wselect = 7;} else {return;}}
        wselect = wselect + 1;
        if (wselect == 1){
        logkonsole("WlanName:", "0");
        strcpy(callback, "wificonnection");
        } else if (wselect == 2) {
            chkonsole(inhalt);
            WIFI_SSID[0] = '\0';
            strncat(WIFI_SSID, inhalt,sizeof(WIFI_SSID) - strlen(WIFI_SSID) - 1);
            logkonsole("Wlan Passwort:", "0");
        } else if (wselect == 3){
            chkonsole(inhalt);
            WIFI_PASS[0] = '\0';
            strncat(WIFI_PASS, inhalt,sizeof(WIFI_PASS) - strlen(WIFI_PASS) - 1);
            wificonnection();
        } else if (wselect == 4){
            logkonsole("Verbinde mit WLAN...", "0");
            if (wifi_init_sta() == 0){
                logkonsole("WlanName:", "0");
                return;}
            logkonsole("IP des zu verbindenen Gerätes:", "0");
        }else if (wselect == 5){
            chkonsole(inhalt);
            strcpy(SERVER_IP, inhalt);
            logkonsole("Username:", "0");
            configASSERT(xEventGroup != NULL);
        } else if (wselect == 6){
            strcpy(SSH_USER, inhalt);
            chkonsole(SSH_USER);
            logkonsole("Passwort:", "0");
    }else if (wselect == 7) {
        strcpy(SSH_PASSWORD, inhalt);
        chkonsole(SSH_PASSWORD);
        wselect = 8;} 
    if (wselect == 8){
        ssh_open();
        if (ssh_open() != 0) {
            wselect = 4;
            logkonsole("IP des zu verbindenen Gerätes:", "0");
            return;}
        save_wifi();
        ssh_shell_open();
        ssh_send_command("hostname", 1);
        xTaskCreate(ssh_shell_task,"ssh_shell",4096,NULL,5,NULL);
        logkonsole("SSH Gestartet. Ihre Befehle:", "0");
    }
     else if (wselect >= 9){
        snprintf(hostname_befehl, sizeof(hostname_befehl),"%s ", SSH_HOSTNAME);
        strcat(hostname_befehl,inhalt);
        /*chkonsole(hostname_befehl);*/
        ssh_shell_send(inhalt);
        ssh_shell_send("\n");
    /*logkonsole(SSH_HOSTNAME);*/
    }}

void button_event(lv_event_t *e){
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) {
        const char *buchstabe = lv_event_get_user_data(e);
        if (strcmp(buchstabe, "<-") == 0) {
            if (strlen(text) > 0) {text[strlen(text) - 1] = '\0';}
        }else if (strcmp(buchstabe, "!_") == 0 ||strcmp(buchstabe, "_!") == 0 || strcmp(buchstabe, "!_!") == 0) {strcat(text, " ");
        }else if (strcmp(buchstabe, "<>") == 0) {
            if (shift == 1) {shift = 0;} else {shift = 1;}
            create_keyboard(1, shift);
        }else if (strcmp(buchstabe, "123") == 0) {
            create_keyboard(1, 2);
        }else if (strcmp(buchstabe, "->") == 0) {
        if (strcmp(callback, "wificonnection") == 0) {
            wificonnection();
            return;}
        } else if (strcmp(buchstabe, "ABC") == 0) {create_keyboard(1, shift);
        }else if (strcmp(buchstabe, "UP") == 0) {create_keyboard(1, 0);}
        else if (strcmp(buchstabe, "^^") == 0) {
            if (shift == -1){
                create_keyboard(1,0);
                logkonsole("Back", "0");
                shift = 0;} else{
            create_keyboard(0,0);
            shift = -1;}
            return;
        }
        else {strcat(text, buchstabe);
        }
        lv_label_set_text(active_field, text);
    }}

void open_ssh_app(){
    create_keyboard(1, 0);
    inputfields(100, 330, 924, 60, "befehl");
    wselect = 0;
    vTaskDelay(pdMS_TO_TICKS(100));
    wificonnection();
}

void initalize(){
    ESP_ERROR_CHECK(esp_hosted_init());
    esp_log_level_set("DISPLAY", ESP_LOG_NONE);
    ESP_ERROR_CHECK(esp_hosted_connect_to_slave());
    esp_err_t err2 = nvs_flash_init();
    if (err2 == ESP_ERR_NVS_NO_FREE_PAGES ||err2 == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err2 = nvs_flash_init();}
    ESP_ERROR_CHECK(err2);
    if (i2c_init() != ESP_OK) {
        ESP_LOGE(TAG, "I2C initialization failed");
        return;}
    if (touch_init() != ESP_OK) {
        ESP_LOGE(TAG, "Touch initialization failed");
        return;}
    esp_ldo_channel_handle_t ldo3 = NULL;
    esp_ldo_channel_config_t ldo3_config = { .chan_id = 3,.voltage_mv = 2500,};
    esp_ldo_acquire_channel(&ldo3_config, &ldo3);
    esp_ldo_channel_handle_t ldo4 = NULL;
    esp_ldo_channel_config_t ldo4_config = {.chan_id = 4,.voltage_mv = 3300,};
    esp_ldo_acquire_channel(&ldo4_config, &ldo4);
    display_init();
    lv_indev_t *touch = lv_indev_create();
    lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touch, touch_read_cb);
}

void app_main(void){
    initalize();
    xEventGroup = xEventGroupCreate();
    configASSERT(xEventGroup != NULL);
    set_lcd_blight(20);
    label = lv_obj_create(lv_screen_active());
    lv_obj_set_size(label, 1024,320);
    lv_obj_set_pos(label, 0, 0);
    lv_obj_set_style_border_width(label, 0, 0);
    lv_obj_set_style_pad_all(label, 0, 0);
    open_ssh_app();
    lvgl_port_unlock();
    while (1) {vTaskDelay(pdMS_TO_TICKS(100));}
}
