#include "ln_kv.h"
#include "ln_kv_api.h"
#include "ln_utils.h"
#include <string.h>

#include <flashdb.h>
#include "osal/osal.h"
static struct fdb_kvdb kvdb = { 0 };
static struct fdb_default_kv default_kv ;
static OS_Semaphore_t fdb_sem = {.handle = NULL};
extern void fla_flash_port_init(uint32_t startAddr, uint32_t endAddr);
static void lock(fdb_db_t db)
{
	if( xTaskGetSchedulerState() == taskSCHEDULER_RUNNING ){
		OS_SemaphoreWait(&fdb_sem,1000);
	} 
}

static void unlock(fdb_db_t db)
{
	if( xTaskGetSchedulerState() == taskSCHEDULER_RUNNING ){
		OS_SemaphoreRelease(&fdb_sem);
	}  
}

kv_err_t ln_kv_init(uint32_t flash_start, uint32_t flash_end, kv_flash_drv_t *flash_drv, kv_flash_prop_t *flash_prop)
{
	OS_SemaphoreCreateBinary(&fdb_sem);
	
    fdb_err_t result;
    fla_flash_port_init(flash_start, flash_end);
    fdb_kvdb_control(&kvdb, FDB_KVDB_CTRL_SET_LOCK, lock);
    fdb_kvdb_control(&kvdb, FDB_KVDB_CTRL_SET_UNLOCK, unlock);
    result = fdb_kvdb_init(&kvdb, "env", "flash", &default_kv, NULL);
    if (result != FDB_NO_ERR) {
        return KV_ERR_INVALID_PARAM;
    }else{
        return KV_ERR_NONE;
    }
}

kv_err_t ln_kv_deinit(void)
{
    if(FDB_NO_ERR == fdb_kvdb_deinit(&kvdb)) {
        return KV_ERR_NONE;
    } else {
        return KV_ERR_NONE;
    }
    
}

kv_err_t ln_kv_set(const char *key, const void *value, size_t value_len)
{
    struct fdb_blob blob;
    fdb_err_t result = FDB_NO_ERR;
    result = fdb_kv_set_blob(&kvdb, key, fdb_blob_make(&blob, value, value_len));
	LOG(LOG_LVL_ERROR,"write KEY %s,VAL %s,%d.\r\n",key,value,*(uint32_t *)value);
    if (result == FDB_NO_ERR) {
        return KV_ERR_NONE;
    } else if (result == FDB_PART_NOT_FOUND) {
        return KV_ERR_INSUFFICIENT_SPACE;
    } else {
        return KV_ERR_FLASH_WRITE_FAILED;
    }
}

kv_err_t ln_kv_get(const char *key, void *value_buf, size_t value_buf_size, size_t *value_len)
{
    struct fdb_blob blob;
    *value_len = fdb_kv_get_blob(&kvdb, key, fdb_blob_make(&blob, value_buf, value_buf_size));
	
	LOG(LOG_LVL_ERROR,"read KEY %s,VAL %s,%d.\r\n",key,value_buf,*(uint32_t *)value_buf);
}

int ln_kv_has_key(const char *key)
{
	extern char *fdb_kv_has_key(fdb_kvdb_t db, const char *key);
    if(fdb_kv_has_key(&kvdb, key) != NULL) {
        return LN_TRUE;
    } else {
        return LN_FALSE;
    }
}

kv_err_t ln_kv_del(const char *key)
{
    fdb_err_t result = FDB_NO_ERR;
    result = fdb_kv_del(&kvdb, key);
    if (result == FDB_NO_ERR) {
        return KV_ERR_NONE;
    } else {
        return KV_ERR_NOT_EXIST;
    }
}

