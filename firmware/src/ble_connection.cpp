#include "ble_connection.h"
#include "atx_power.h"
#include "ota_update.h"
#include "instruments.h"
#include "laboratory_mode.h"
#include "player_mode.h"
#include "motion_bus.h"
#include "service_mode.h"
#include "panel.h"
#include "esp_ble_conn_mgr.h"
#include "esp_event.h"
#include "esp_log.h"
#include "host/ble_gap.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
char lastReply[512]="IDLE";
void describe(char* text, size_t capacity);
std::atomic<uint16_t> connectionHandle{0xffff};
std::atomic<bool> started{false};
// FFF2 event v1: version, type, sequence LE32, typed payload (<=20 bytes).
void put32(uint8_t* bytes, uint32_t value) {
    for (int i=0;i<4;++i) bytes[i]=(value>>(8*i))&0xff;
}
void notify(uint8_t* bytes, uint16_t length) {
    if(connectionHandle==0xffff)return;
    esp_ble_conn_data_t message={};message.type=BLE_CONN_UUID_TYPE_16;
    message.uuid.uuid16=0xfff2;message.data=bytes;message.data_len=length;
    esp_err_t error=esp_ble_conn_notify_by_handle(connectionHandle,&message);
    if(error!=ESP_OK)ESP_LOGD("connection","state notification: %s",esp_err_to_name(error));
}
void notify_atx(atx::State state) {
    uint8_t bytes[7]={1,1};put32(bytes+2,state.sequence);bytes[6]=state.on?1:0;
    notify(bytes,sizeof(bytes));
}
void notify_rails(atx::Rails rails) {
    uint8_t bytes[7]={1,5};put32(bytes+2,rails.sequence);bytes[6]=rails.ok?1:0;
    notify(bytes,sizeof(bytes));
}
void notify_button(uint8_t button,uint32_t sequence) {
    uint8_t bytes[7]={1,6};put32(bytes+2,sequence);bytes[6]=button;
    notify(bytes,sizeof(bytes));
}
void notify_laboratory(int device,fdd::State s) {
    uint8_t bytes[20]={1,3};put32(bytes+2,s.sequence);bytes[6]=device;bytes[7]=(uint8_t)s.phase;
    put32(bytes+8,s.batch);bytes[12]=(uint8_t)s.error;
    bytes[13]=(s.track_valid?1:0)|(s.track0?2:0)|(s.left?4:0)|(s.toward_zero?8:0);
    bytes[14]=s.steps&255;bytes[15]=s.steps>>8;put32(bytes+16,s.elapsed);notify(bytes,20);
    bytes[1]=4;put32(bytes+7,s.rate);put32(bytes+11,s.duration);
    bytes[15]=s.return_steps&255;bytes[16]=s.return_steps>>8;
    bytes[17]=s.position&255;bytes[18]=(s.position>>8)&255;bytes[19]=0;notify(bytes,20);
}
void notify_firmware(ota::State state) {
    uint8_t bytes[15]={1,2};put32(bytes+2,state.sequence);bytes[6]=state.stage;
    put32(bytes+7,state.received);put32(bytes+11,(uint32_t)state.error);
    notify(bytes,sizeof(bytes));
}
esp_err_t output(const char* value,uint8_t** data,uint16_t* length,uint8_t* status){
    *length=strlen(value);*data=(uint8_t*)malloc(*length);
    if(!*data)return ESP_ERR_NO_MEM;
    memcpy(*data,value,*length);*status=0;return ESP_OK;
}
esp_err_t command(const uint8_t* input,uint16_t size,uint8_t** data,uint16_t* length,void*,uint8_t* status){
    if(!input)return output(lastReply,data,length,status);
    *status=0;*data=nullptr;*length=0;
    if(size==0||size>=64){*status=0x0d;return ESP_ERR_INVALID_SIZE;}
    char line[64];memcpy(line,input,size);line[size]=0;
    if(!strncmp(line,"PING ",5) && strlen(line+5)>0 && strspn(line+5,"0123456789")==strlen(line+5)){
        snprintf(lastReply,sizeof(lastReply),"PONG %s",line+5);
    }else if(!strcmp(line,"ATX ON") || !strcmp(line,"ATX OFF")){
        bool accepted=atx::set(!strcmp(line,"ATX ON"));
        const char* refused=!strcmp(line,"ATX ON")&&!atx::panel_ready()?"ERR PANEL":"ERR MAINTENANCE";
        snprintf(lastReply,sizeof(lastReply),"%s",accepted?(atx::is_on()?"ATX ON":"ATX OFF"):refused);
    }else if(!strncmp(line,"LAB ",4)){
        laboratory::command(line,lastReply,sizeof(lastReply));
    }else if(!strncmp(line,"LSM ",4)){
        laboratory::lsm_command(line,lastReply,sizeof(lastReply));
    }else if(!strncmp(line,"HDD ",4)){
        laboratory::hdd_command(line,lastReply,sizeof(lastReply));
    }else if(!strncmp(line,"PLR ",4)){
        player::command(line,lastReply,sizeof(lastReply));
    }else if(!strncmp(line,"SVC ",4)){
        service_mode::command(line,lastReply,sizeof(lastReply));
    }else if(!strcmp(line,"BUS TEST ON") || !strcmp(line,"BUS TEST OFF")){
        bool enabled=!strcmp(line,"BUS TEST ON");
        strcpy(lastReply,service_mode::set_bus_test(enabled)?line:"ERR BUS BUSY");
    }else if(!strncmp(line,"FDD SELECT ",11)){
        unsigned device=0,select=0;char end=0;
        auto result=instruments::Result::invalid;
        if(sscanf(line,"FDD SELECT %u DS%u %c",&device,&select,&end)==2 && select<=2)
            result=instruments::set_fdd_select((int)device,(fdd::Line)select);
        strcpy(lastReply,result==instruments::Result::ok?line:
               result==instruments::Result::busy?"ERR FDD BUSY":
               result==instruments::Result::storage?"ERR FDD STORAGE":"ERR FDD INVALID");
    }else if(!strcmp(line,"ATX PREPARE")){
        strcpy(lastReply,atx::prepare()?"ATX OFF":"ERR LAB BUSY");
    }else if(!strcmp(line,"INFO")){
        describe(lastReply,sizeof(lastReply));
    }else if(!strcmp(line,"CONFIRM")){
        snprintf(lastReply,sizeof(lastReply),"%s",ota::confirm()==ESP_OK?"VALID":"ERR CONFIRM");
    }else if(!strcmp(line,"REBOOT")){
        snprintf(lastReply,sizeof(lastReply),"%s",ota::reboot()==ESP_OK?"REBOOTING":"ERR REBOOT");
    }else{snprintf(lastReply,sizeof(lastReply),"ERR COMMAND");*status=0x13;return ESP_ERR_INVALID_ARG;}
    return ESP_OK;
}
void describe(char* text, size_t capacity){
    ota::describe(text,capacity);
    ble_gap_conn_desc description={};
    if(connectionHandle!=0xffff && ble_gap_conn_find(connectionHandle,&description)==0){
        size_t end=strlen(text)-1;
        snprintf(text+end,capacity-end,",\"interval_us\":%u,\"latency\":%u}",description.conn_itvl*1250,description.conn_latency);
    }
    size_t end=strlen(text)-1;
    auto state=atx::state();
    snprintf(text+end,capacity-end,",\"atx_on\":%s,\"atx_sequence\":%lu,\"events_version\":1,\"laboratory_version\":1}",state.on?"true":"false",(unsigned long)state.sequence);
    end=strlen(text)-1;
    int faults=motion::faults();
    char fault_text[12]="null";
    if(faults>=0)snprintf(fault_text,sizeof(fault_text),"%d",faults);
    // select_lines: one digit per FDD 1-8, the DSx index (0, 1 or 2). INFO
    // must stay within the 512-byte FFF1 reply.
    fdd::Line lines[fdd::count];instruments::fdd_select_lines(lines);
    char select_text[fdd::count+1];
    for(int i=0;i<fdd::count;++i)select_text[i]=(char)('0'+(int)lines[i]);
    select_text[fdd::count]=0;
    auto rails=atx::rails();
    snprintf(text+end,capacity-end,",\"pwr_ok\":%s,\"pwr_ok_sequence\":%lu,\"bus_test\":%s,\"service\":%s,\"actuator_faults\":%s,\"select_lines\":\"%s\",\"panel\":%s,\"i2c\":\"%s\",\"fdd_count\":%d}",
             rails.ok?"true":"false",(unsigned long)rails.sequence,
             motion::bus_test_active()?"true":"false",service_mode::active()?"true":"false",fault_text,select_text,
             panel::present()?"true":"false",panel::bus(),fdd::count);
}
// FFF3: song plan chunks, written without response (docs/BLE-PROTOCOL.md#fff3-song-plan-upload).
esp_err_t song_chunk(const uint8_t* input,uint16_t size,uint8_t** data,uint16_t* length,void*,uint8_t* status){
    *status=0;*data=nullptr;*length=0;
    if(input)player::upload(input,size);
    return ESP_OK;
}
esp_err_t info(const uint8_t*,uint16_t,uint8_t** data,uint16_t* length,void*,uint8_t* status){
    char text[512];describe(text,sizeof(text));
    return output(text,data,length,status);
}
void event(void*,esp_event_base_t,int32_t id,void* value){
    if(id==ESP_BLE_CONN_EVENT_DISCONNECTED){
        if(value)ESP_LOGW("connection","disconnected reason=0x%x",((esp_ble_conn_event_data_t*)value)->disconnected.reason);
        connectionHandle=0xffff;strcpy(lastReply,"IDLE");ota::disconnected();
        // Service mode never outlives the client that drives it.
        service_mode::end();
    }
    if(id==ESP_BLE_CONN_EVENT_CONNECTED && value){
        auto* event=(esp_ble_conn_event_data_t*)value;
        connectionHandle=event->connected.conn_handle;
        ble::request_fast_link();
    }
}
}
esp_err_t ble::init(){
    // Preserve the discovery identifier used by existing Surrklank installations.
    esp_ble_conn_config_t config={};strcpy((char*)config.device_name,"EM-MIDI-IDF");
    config.include_service_uuid=1;config.adv_uuid_type=BLE_CONN_UUID_TYPE_16;config.adv_uuid16=0x8018;
    esp_err_t error=esp_ble_conn_init(&config);if(error!=ESP_OK)return error;
    static esp_ble_conn_character_t chars[3]={};
    chars[0].name="command";chars[0].type=BLE_CONN_UUID_TYPE_16;chars[0].uuid.uuid16=0xfff1;
    chars[0].flag=BLE_CONN_GATT_CHR_READ|BLE_CONN_GATT_CHR_WRITE;chars[0].uuid_fn=command;
    chars[1].name="information";chars[1].type=BLE_CONN_UUID_TYPE_16;chars[1].uuid.uuid16=0xfff2;
    chars[1].flag=BLE_CONN_GATT_CHR_READ|BLE_CONN_GATT_CHR_NOTIFY;chars[1].uuid_fn=info;
    chars[2].name="song";chars[2].type=BLE_CONN_UUID_TYPE_16;chars[2].uuid.uuid16=0xfff3;
    chars[2].flag=BLE_CONN_GATT_CHR_WRITE_NO_RSP;chars[2].uuid_fn=song_chunk;
    static esp_ble_conn_svc_t service={};service.type=BLE_CONN_UUID_TYPE_16;service.uuid.uuid16=0xfff0;
    service.nu_lookup_count=3;service.nu_lookup=chars;
    error=esp_ble_conn_add_svc(&service);if(error!=ESP_OK)return error;
    atx::set_listener(notify_atx);
    atx::set_rails_listener(notify_rails);
    panel::set_listener(notify_button);
    ota::set_listener(notify_firmware);
    instruments::set_fdd_listener(notify_laboratory);
    return esp_event_handler_register(BLE_CONN_MGR_EVENTS,ESP_EVENT_ANY_ID,event,nullptr);
}
esp_err_t ble::start(){esp_err_t error=esp_ble_conn_start();started=error==ESP_OK;return error;}
bool ble::connected(){return connectionHandle!=0xffff;}
// The connection manager advertises again after a disconnect.
ble::Link ble::link(){return connected()?Link::connected:started?Link::advertising:Link::off;}
int ble::rssi(){
    int8_t value=0;uint16_t handle=connectionHandle;
    return handle!=0xffff && ble_gap_conn_rssi(handle,&value)==0 ? value : 0;
}

esp_err_t ble::request_fast_link(){
    if(connectionHandle==0xffff)return ESP_ERR_INVALID_STATE;
    esp_ble_conn_params_t parameters={};parameters.itvl_min=12;parameters.itvl_max=12;parameters.supervision_timeout=400;
    esp_err_t dle=esp_ble_conn_set_data_len(connectionHandle,251,2120);
    esp_err_t interval=esp_ble_conn_update_params(connectionHandle,&parameters);
    ESP_LOGI("connection","DLE request: %s; interval request: %s",esp_err_to_name(dle),esp_err_to_name(interval));
    return interval;
}
