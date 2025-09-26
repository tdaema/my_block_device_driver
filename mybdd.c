/* https://pctec.org/tech/blq-mq方式の簡単なブロックデバイスlinux5-0/ を参考に作成 */

/* その他参考になりそうな資料
 * https://qiita.com/office-itou/items/0527dc097c241e67440c 
 * https://linux-kernel-labs.github.io/refs/pull/188/merge/labs/block_device_drivers.html
 * https://linux-kernel-labs.github.io/refs/heads/master/labs/block_device_drivers.html
 * http://github.com/CodeImp/blkdev
 * https://zenn.dev/a_kawashiro/articles/387fa97163dd66
 */

/* MACROS */

#include <linux/module.h>
#include <linux/blkdev.h>
#include <linux/blk-mq.h>
#include <linux/fs.h>
#include <linux/types.h>

#define MYBDD_FIRST_MINOR     (0)
#define MYBDD_MINOR_CNT       (1)
#define MYBDD_DEVICE_SIZE     (128)            /* sector数 */
#define MYBDD_SECTOR_SIZE     (512)            /* sectorのサイズ */

#define SUCCESS         0

#define mybdd_printk_info(...)        \
    do { \
        pr_info("%s:%s():%d", "MYRAMDISK" ,__func__, __LINE__); \
        pr_info("    " __VA_ARGS__); \
    } while (0)

#define mybdd_printk_error(...)        \
    do { \
        pr_err("%s:%s():%d", "MYRAMDISK" ,__func__, __LINE__); \
        pr_err("    " __VA_ARGS__); \
    } while (0)

/* TYPES */

// The internal representation of our device
typedef struct mybdd_device_s
{
    sector_t capacity;// Device size sector
    u8 * data; // The data aray. u8 - 8 bytes
    atomic_t open_counter; // How many openers

    struct blk_mq_tag_set tag_set;
    struct request_queue * queue; // For mutual exclusion

    struct gendisk * disk; // The gendisk structure
} mybdd_device_t;

typedef struct mybdd_info_s {
  	unsigned int  mybdd_major;
    const char*   mybdd_name;
    mybdd_device_t* mybdd_device;
    u8 *dev_data;                    /* Array where the disk stores its data. kallocで取得 */
} mybdd_info_t;

/* PROTOTYPE */
static blk_status_t mybdd_queue_rq(struct blk_mq_hw_ctx * hctx, const struct blk_mq_queue_data * bd);
static int mybdd_open(struct block_device *bdev, fmode_t mode);
static int do_simple_request(struct request * rq, unsigned int * nr_bytes);
static void mybdd_remove_device(void);

/* VARIABLES */
static const struct block_device_operations fops = {
    .owner = THIS_MODULE,
    .open = mybdd_open,
};

static struct blk_mq_ops mq_ops = {
    .queue_rq = mybdd_queue_rq,
};

static mybdd_info_t info = {
    .mybdd_major = 0,
    .mybdd_name = "myramdisk",
    .mybdd_device = NULL,
    .dev_data   = NULL,
};

/* FUNCTIONS */
static void hexdump(u8* buf, int size)
{
    const int hexSize = (size / 16) + ((size % 16) ? 1 : 0);
    u8* pos = buf;
    for (int i = 0; i < hexSize; i++) {
        mybdd_printk_info("%02x %02x %02x %02x %02x %02x %02x %02x - %02x %02x %02x %02x %02x %02x %02x %02x" 
                ,*(pos)
                ,*(pos+1)
                ,*(pos+2)
                ,*(pos+3)
                ,*(pos+4)
                ,*(pos+5)
                ,*(pos+6)
                ,*(pos+7)
                ,*(pos+8)
                ,*(pos+9)
                ,*(pos+10)
                ,*(pos+11)
                ,*(pos+12)
                ,*(pos+13)
                ,*(pos+14)
                ,*(pos+15));
        pos += 16;
    }
}

static u8* get_buf_addr(void) 
{
    return (u8*)info.dev_data;
}


static blk_status_t mybdd_queue_rq(struct blk_mq_hw_ctx * hctx, const struct blk_mq_queue_data * bd)
{
    mybdd_printk_info("called %s()\n", __func__);
    blk_status_t status = BLK_STS_OK;
    struct request* rq = bd->rq;

    blk_mq_start_request(rq);
    mybdd_printk_info("blk_mq_start_request called\n");

    {
        unsigned int nr_bytes = 0;

        if (do_simple_request(rq, &nr_bytes) != SUCCESS) {
            status = BLK_STS_IOERR;
        }

        mybdd_printk_info("request process %d bytes \n", nr_bytes);

        if (blk_update_request(rq, status, nr_bytes)) { 
            BUG();
        }
        __blk_mq_end_request(rq, status);
    }

    return BLK_STS_OK; // always return ok
}

static int mybdd_open(struct block_device *bdev, fmode_t mode)
{
    mybdd_printk_info("called %s()\n", __func__);
    unsigned unit = iminor(bdev->bd_inode);
    if (unit > MYBDD_MINOR_CNT)
        return -ENODEV;

    mybdd_printk_info("opened unit=%d\n", unit);
    return 0;
}

static void mybdd_remove_device(void)
{
    mybdd_device_t * dev = info.mybdd_device;
    if (dev) {
        if (dev->disk) {
            del_gendisk(dev->disk);
        }

        // if (dev-> queue) {
        //     blk_cleanup_queue (dev-> queue);
        //     dev-> queue = NULL;
        // }

        if (dev->tag_set.tags) {
            blk_mq_free_tag_set(&dev->tag_set);
        }

        if (dev->disk) {
            put_disk(dev->disk);
            dev-> disk = NULL;
        }

        kfree(dev);
        info.mybdd_device = NULL;

        mybdd_printk_info("blkdev: simple block device was removed  \n");
    }
}

static int do_simple_request(struct request * rq, unsigned int * nr_bytes)
{
    int ret = SUCCESS;
    struct bio_vec bvec; /* linux/bvec.h */
    struct req_iterator iter;
    // mybdd_device_t * dev = rq-> q-> queuedata;
    loff_t pos = blk_rq_pos (rq) << SECTOR_SHIFT;
    // loff_t dev_size = (loff_t)(dev->capacity << SECTOR_SHIFT);

    // mybdd_printk_info("dev_cpacity %lld", dev->capacity);
    // mybdd_printk_info("SECTOR_SHIFT %lld", SECTOR_SHIFT);
    // mybdd_printk_info("dev_size %lld", dev_size);
    int counter = 0;

    rq_for_each_segment(bvec, rq, iter)
    {
        mybdd_printk_info("for_each %d\n", counter);
        unsigned long b_len = bvec.bv_len;
        bool isWriteDir = rq_data_dir (rq);
        void* b_buf = page_address(bvec.bv_page) + bvec.bv_offset;

        mybdd_printk_info("request start from sector %ld \n", blk_rq_pos(rq));
        mybdd_printk_info("dir=%s\n", isWriteDir ? "write" : "read");
        mybdd_printk_info("b_len=%lld\n", b_len);
        mybdd_printk_info("bvec.bv_page=0x%llx\n", bvec.bv_page);
        mybdd_printk_info("bvec.bv_offset=0x%llx\n", bvec.bv_offset);
        mybdd_printk_info("b_buf=0x%p\n", b_buf);

        if (isWriteDir) { // WRITE
            memcpy (get_buf_addr() + pos, b_buf, b_len);
        } else { // READ
            memcpy (b_buf, get_buf_addr() + pos, b_len);
        }

        hexdump(b_buf, b_len); // debug用

        pos += b_len;
        * nr_bytes += b_len;

        counter++;
    }

    return ret;
}

static int mybdd_add_device(void)
{
    mybdd_printk_info("called %s()\n", __func__);
    int ret = SUCCESS;
    mybdd_device_t *dev = kzalloc(sizeof(mybdd_device_t), GFP_KERNEL);
    if (dev == NULL) {
        mybdd_printk_error("unable to allocate %ld bytes\n", sizeof(mybdd_device_t));
        return -ENOMEM;
    }
    info.mybdd_device = dev;

    /* ramdiskとしてのメモリの実体を作成 */
    if ((info.dev_data = kzalloc(MYBDD_DEVICE_SIZE * MYBDD_SECTOR_SIZE, GFP_KERNEL)) == NULL) {
        mybdd_printk_error("kzalloc failure\n");
        return -ENOMEM;
    }

    dev->capacity = MYBDD_DEVICE_SIZE;

    {// リクエストキュー初期化

        // blk-mq タグセット設定(blk_mq_alloc_sq_tag_set()の実装を参考にした
        dev->tag_set.ops = &mq_ops;
        dev->tag_set.nr_hw_queues = 1;
	    dev->tag_set.nr_maps = 1;
        dev->tag_set.queue_depth = 128;
        dev->tag_set.numa_node = NUMA_NO_NODE;
        dev->tag_set.flags = BLK_MQ_F_SHOULD_MERGE;
        //dev->tag_set.cmd_size = 0; // sizeof (mybdd_cmd_t);
        //dev->tag_set.driver_data = dev;

        ret = blk_mq_alloc_tag_set(&(dev->tag_set));
        if (ret) {
            mybdd_printk_error("blk_mq_alloc_tag_set() failed\n");
            return ret;
        }
    }

    {// configure disk
        struct gendisk * disk = blk_mq_alloc_disk(&dev->tag_set, &dev);
        if (disk == NULL) {
            mybdd_printk_error("Failed to allocate disk\n");
            return -ENOMEM;
        }
        // null_blk 参考
        dev->queue = disk->queue;

        // disk-> flags | = GENHD_FL_NO_PART_SCAN; // only one partition
        // disk-> flags | = GENHD_FL_EXT_DEVT;
        disk->flags |= GENHD_FL_REMOVABLE;

        disk->major = info.mybdd_major;
        disk->first_minor = MYBDD_FIRST_MINOR;
        disk->minors = MYBDD_MINOR_CNT;
        disk->fops = &fops;
        disk->private_data = dev;
        disk->queue = dev->queue;
        sprintf(disk->disk_name, info.mybdd_name);
        set_capacity(disk, dev->capacity);

        dev->disk = disk;
        add_disk(disk);
    }

    mybdd_printk_info("simple block device was created\n");

    if (ret) {
        mybdd_remove_device();
        mybdd_printk_error("Failed add block device\n");
    }

    return ret;
}

/* load時 */
static int __init mybdd_init (void)
{
	int ret = SUCCESS;
    mybdd_printk_info("called %s()\n", __func__);
    /* ブロックデバイス登録 */
    // the requested major device number [1..255]. If major=0, try to allocate any unused major number.
	info.mybdd_major = register_blkdev(info.mybdd_major, 
                                       info.mybdd_name);
	if (info.mybdd_major <= 0) {
		mybdd_printk_error("unable to get major number\n");
		return -EBUSY;
	}
    mybdd_printk_info("major number=%d\n", info.mybdd_major);

	ret = mybdd_add_device();
	if (ret) {
		mybdd_printk_error("unable to get major number\n");
		unregister_blkdev(info.mybdd_major, info.mybdd_name);
    }

	return ret;
}

/* unload時 */
static void __exit mybdd_exit(void)
{
	mybdd_remove_device();

	if (info.mybdd_major > 0) {
		unregister_blkdev(info.mybdd_major, info.mybdd_name);
    }
}

module_init(mybdd_init);
module_exit(mybdd_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Block device Ram Disk Driver");
MODULE_DESCRIPTION("Minimal blk-mq null block driver for kernel 6.1.x");

