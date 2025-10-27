#define TAG "FS"
#include "fs.h"

static lv_fs_drv_t fs_drv;

// 手动实现 LVGL 文件系统回调
static void * littlefs_open_cb(lv_fs_drv_t * drv, const char * path, lv_fs_mode_t mode)
{
    // ESP_LOGW(TAG,"littlefs_open_cb=========");
    FILE * f = NULL;
    const char * mode_str = "";
    
    if(mode == LV_FS_MODE_RD) mode_str = "rb";
    else if(mode == LV_FS_MODE_WR) mode_str = "wb";
    else if(mode == (LV_FS_MODE_RD | LV_FS_MODE_WR)) mode_str = "rb+";
    
    // ESP_LOGW(TAG,"path=========%s",path);
    // 正确处理两种路径格式
    char full_path[256];
    if (path[0] == '/' && path[1] == 'A' && path[2] == '/') {
        // 格式: "/A/filename.ext" (来自直接调用 lv_fs_open)
        snprintf(full_path, sizeof(full_path), "/littlefs/%s", path + 3);  // 跳过 "/A/"
    } else if (path[0] == 'A' && path[1] == ':') {
        snprintf(full_path, sizeof(full_path), "/littlefs%s", path+2);  // 直接使用
    } else if (path[0] == '/') {
        // 格式: "/filename.ext" (来自 lv_img_set_src)
        snprintf(full_path, sizeof(full_path), "/littlefs%s", path);  // 直接使用
    } else {
        // 格式: "filename.ext" (其他情况)
        snprintf(full_path, sizeof(full_path), "/littlefs/%s", path);
    }
    // ESP_LOGW(TAG,"full_path=========%s",full_path);

    f = fopen(full_path, mode_str);
    return f;
}

static lv_fs_res_t littlefs_close_cb(lv_fs_drv_t * drv, void * file_p)
{
    fclose((FILE*)file_p);
    return LV_FS_RES_OK;
}

static lv_fs_res_t littlefs_read_cb(lv_fs_drv_t * drv, void * file_p, void * buf, uint32_t btr, uint32_t * br)
{
    // ESP_LOGW(TAG,"littlefs_read_cb=========");
    *br = fread(buf, 1, btr, (FILE*)file_p);
    return LV_FS_RES_OK;
}

static lv_fs_res_t littlefs_seek_cb(lv_fs_drv_t * drv, void * file_p, uint32_t pos, lv_fs_whence_t whence)
{
    int std_whence;
    switch(whence) {
        case LV_FS_SEEK_SET: std_whence = SEEK_SET; break;
        case LV_FS_SEEK_CUR: std_whence = SEEK_CUR; break;
        case LV_FS_SEEK_END: std_whence = SEEK_END; break;
        default: return LV_FS_RES_INV_PARAM;
    }
    fseek((FILE*)file_p, pos, std_whence);
    return LV_FS_RES_OK;
}

static lv_fs_res_t littlefs_tell_cb(lv_fs_drv_t * drv, void * file_p, uint32_t * pos_p)
{
    *pos_p = ftell((FILE*)file_p);
    return LV_FS_RES_OK;
}

// 初始化文件系统
void init_filesystem(void)
{
    // 挂载 joltwallet littlefs
    esp_vfs_littlefs_conf_t conf = {
        .base_path = "/littlefs",
        .partition_label = "storage",
        .format_if_mount_failed = true,
        .dont_mount = false,
    };

    
    esp_err_t ret = esp_vfs_littlefs_register(&conf);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to mount LittleFS (%s)", esp_err_to_name(ret));
        return;
    }
    
    lv_fs_drv_init(&fs_drv);
    fs_drv.letter = 'A';
    fs_drv.open_cb = littlefs_open_cb;
    fs_drv.close_cb = littlefs_close_cb;
    fs_drv.read_cb = littlefs_read_cb;
    fs_drv.seek_cb = littlefs_seek_cb;
    fs_drv.tell_cb = littlefs_tell_cb;
    
    lv_fs_drv_register(&fs_drv);
    
    ESP_LOGI(TAG, "Filesystem initialized");
}