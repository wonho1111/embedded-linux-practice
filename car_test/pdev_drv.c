#include <linux/init.h>
#include <linux/module.h>
#include <linux/types.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/errno.h>
#include <linux/uaccess.h>
#include <linux/delay.h>
#include <linux/ioport.h>
#include <asm/io.h>
#include <linux/interrupt.h>
#include <linux/gpio.h>
#include <linux/spinlock.h>
#include <linux/wait.h>
#include <linux/workqueue.h>
#include <linux/jiffies.h>
#include <linux/platform_device.h>
#include <linux/version.h>
#include <linux/mod_devicetable.h>
#include <linux/property.h>

#include "my_ioctl.h"

#define DEVICE_NAME	"my_pdev"
#define SIDE_COUNT	2		/* 0: 좌(KEY1/LED1), 1: 우(KEY2/LED2) */
#define DEBOUNCE_MS	200
#define BLINK_HALF_MS	500		/* 0.5초 켜짐 / 0.5초 꺼짐 */

static unsigned int device_major = 120;
static unsigned int device_minor_start = 0;
static unsigned int device_minor_count = SIDE_COUNT;
static dev_t devt;
static struct cdev *my_cdev;

#define RP1_PERI_BASE		0x1f00000000UL

/* IO_BANK0 */
#define IO_GPIOn_CTRL(n)	(0x004 + (n) * 8)

/* SYS_RIO0 */
#define RIO_SET_OUT		0x2000
#define RIO_SET_OE		0x2004
#define RIO_CLR_OUT		0x3000
#define RIO_CLR_OE		0x3004

/* PADS_BANK0 */
#define PADS_GPIOn(n)		(0x04 + (n) * 4)

static volatile unsigned long io_base;
static volatile unsigned long rio_base;
static volatile unsigned long pads_base;

static resource_size_t io_phy_base;
static resource_size_t io_phy_size;
static resource_size_t rio_phy_base;
static resource_size_t rio_phy_size;
static resource_size_t pads_phy_base;
static resource_size_t pads_phy_size;

/* 좌/우 한 쪽(키 1개 + LED 1개)의 상태. ISR/work/ioctl/read가 같이 쓰므로 공유 */
struct side_t {
	int led_gpio;
	int key_gpio;
	int irq;
	int key_event;			/* 키 눌림 메모 (lock으로 보호) */
	unsigned long last_jiffies;	/* 디바운스용 */
	int blinking;			/* 깜빡임 중 여부 */
	int led_state;
	spinlock_t lock;
	wait_queue_head_t wq_key;
	struct delayed_work blink_work;
};
static struct side_t side[SIDE_COUNT];
static int irq_enabled;

/* ---------- LED ---------- */
static void led_init(int gpio)
{
	iowrite32((0x1 << gpio), (void *)(rio_base + RIO_CLR_OUT));
	iowrite32((0x1 << gpio), (void *)(rio_base + RIO_SET_OE));
	iowrite32((ioread32((void *)(io_base + IO_GPIOn_CTRL(gpio))) & ~((0xf << 12) | (0x1f << 0))) | (0x5 << 0), (void *)(io_base + IO_GPIOn_CTRL(gpio)));
	iowrite32((ioread32((void *)(pads_base + PADS_GPIOn(gpio))) & ~(0x1 << 7)) | (0x1 << 6), (void *)(pads_base + PADS_GPIOn(gpio)));
}

static void led_set(struct side_t *s, int on)
{
	s->led_state = on;
	if (on)
		iowrite32((0x1 << s->led_gpio), (void *)(rio_base + RIO_SET_OUT));
	else
		iowrite32((0x1 << s->led_gpio), (void *)(rio_base + RIO_CLR_OUT));
}

/* 0.5초마다 LED 반전하고 다시 예약 (delayed work) */
static void blink_work_fn(struct work_struct *work)
{
	struct side_t *s = container_of(to_delayed_work(work), struct side_t, blink_work);
	unsigned long flags;
	int again;

	spin_lock_irqsave(&s->lock, flags);
	again = s->blinking;
	spin_unlock_irqrestore(&s->lock, flags);
	if (!again)
		return;

	led_set(s, !s->led_state);
	schedule_delayed_work(&s->blink_work, msecs_to_jiffies(BLINK_HALF_MS));
}

static void blink_start(struct side_t *s)
{
	unsigned long flags;

	spin_lock_irqsave(&s->lock, flags);
	if (s->blinking) {
		spin_unlock_irqrestore(&s->lock, flags);
		return;
	}
	s->blinking = 1;
	spin_unlock_irqrestore(&s->lock, flags);

	led_set(s, 1);
	schedule_delayed_work(&s->blink_work, msecs_to_jiffies(BLINK_HALF_MS));
}

static void blink_stop(struct side_t *s)
{
	unsigned long flags;

	spin_lock_irqsave(&s->lock, flags);
	s->blinking = 0;
	spin_unlock_irqrestore(&s->lock, flags);

	cancel_delayed_work_sync(&s->blink_work);
	led_set(s, 0);
}

/* ---------- KEY (threaded irq) ---------- */
static void key_interrupt_init(int gpio)
{
	iowrite32((ioread32((void *)(pads_base + PADS_GPIOn(gpio))) & ~(0x3 << 2)) | (0x1 << 6), (void *)(pads_base + PADS_GPIOn(gpio)));
}

/* hard irq: 디바운스만 확인하고 스레드로 넘김 */
static irqreturn_t key_hard_isr(int irq, void *dev_id)
{
	struct side_t *s = dev_id;

	if (time_before(jiffies, s->last_jiffies + msecs_to_jiffies(DEBOUNCE_MS)))
		return IRQ_HANDLED;
	s->last_jiffies = jiffies;
	return IRQ_WAKE_THREAD;
}

/* thread: 키 눌림 메모를 세트하고 read 대기자를 깨움 */
static irqreturn_t key_thread_fn(int irq, void *dev_id)
{
	struct side_t *s = dev_id;
	unsigned long flags;

	spin_lock_irqsave(&s->lock, flags);
	s->key_event = 1;
	spin_unlock_irqrestore(&s->lock, flags);
	wake_up_interruptible(&s->wq_key);
	return IRQ_HANDLED;
}

/* ---------- file operations ---------- */
static int device_open(struct inode *inode, struct file *filp)
{
	int minor = iminor(inode);

	if (minor >= SIDE_COUNT)
		return -ENODEV;
	filp->private_data = &side[minor];
	return 0;
}

static int device_release(struct inode *inode, struct file *filp)
{
	return 0;
}

/* 키가 눌릴 때까지 블로킹 */
static ssize_t device_read(struct file *filp, char __user *buf, size_t count, loff_t *f_pos)
{
	struct side_t *s = filp->private_data;
	unsigned long flags;
	char c = 'K';

	if (count < 1)
		return -EINVAL;

	if (!s->key_event) {
		if (filp->f_flags & O_NONBLOCK)
			return -EAGAIN;
		if (wait_event_interruptible(s->wq_key, s->key_event))
			return -ERESTARTSYS;
	}

	spin_lock_irqsave(&s->lock, flags);
	s->key_event = 0;
	spin_unlock_irqrestore(&s->lock, flags);

	if (copy_to_user(buf, &c, 1))
		return -EFAULT;
	return 1;
}

static void irq_all_enable(void)
{
	int i;
	unsigned long flags;

	if (irq_enabled)
		return;
	for (i = 0; i < SIDE_COUNT; i++) {
		spin_lock_irqsave(&side[i].lock, flags);
		side[i].key_event = 0;	/* 꺼져 있는 동안의 찌꺼기 제거 */
		spin_unlock_irqrestore(&side[i].lock, flags);
		enable_irq(side[i].irq);
	}
	irq_enabled = 1;
}

static void irq_all_disable(void)
{
	int i;

	if (!irq_enabled)
		return;
	for (i = 0; i < SIDE_COUNT; i++)
		disable_irq(side[i].irq);
	irq_enabled = 0;
}

static long device_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
	struct side_t *s = filp->private_data;
	int ret = 0;

	switch (cmd) {
	case MY_IOCTL_CMD_LED_BLINK_START:
		blink_start(s);
		break;
	case MY_IOCTL_CMD_LED_BLINK_STOP:
		blink_stop(s);
		break;
	case MY_IOCTL_CMD_IRQ_EN:
		irq_all_enable();
		break;
	case MY_IOCTL_CMD_IRQ_DIS:
		irq_all_disable();
		break;
	default:
		printk("pdev: unknown command\n");
		ret = -EINVAL;
		break;
	}

	return ret;
}

static const struct file_operations my_fops = {
	.owner = THIS_MODULE,
	.open = device_open,
	.release = device_release,
	.read = device_read,
	.unlocked_ioctl = device_ioctl,
};

/* ---------- platform driver ---------- */
static const struct of_device_id my_pdev_of_match[] = {
	{ .compatible = "my-pdev", },
	{ },
};
MODULE_DEVICE_TABLE(of, my_pdev_of_match);

static int driver_probe(struct platform_device *pdev)
{
	int ret, i;
	struct resource *res;
	u32 led_gpios[SIDE_COUNT], key_gpios[SIDE_COUNT];
	struct device *dev = &pdev->dev;

	printk("pdev: device_init\n");

	devt = MKDEV(device_major, device_minor_start);
	ret = register_chrdev_region(devt, device_minor_count, "my_device");
	if (ret < 0) {
		printk("pdev: can't get major %d\n", device_major);
		goto err0;
	}

	my_cdev = cdev_alloc();
	my_cdev->ops = &my_fops;
	my_cdev->owner = THIS_MODULE;
	ret = cdev_add(my_cdev, devt, device_minor_count);
	if (ret) {
		printk("pdev: can't add device %d\n", devt);
		goto err1;
	}

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res) { ret = -ENODEV; goto err9; }
	io_phy_base = res->start;
	io_phy_size = res->end - res->start;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 1);
	if (!res) { ret = -ENODEV; goto err9; }
	rio_phy_base = res->start;
	rio_phy_size = res->end - res->start;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 2);
	if (!res) { ret = -ENODEV; goto err9; }
	pads_phy_base = res->start;
	pads_phy_size = res->end - res->start;

	if (device_property_read_u32_array(dev, "led_gpios", led_gpios, SIDE_COUNT) ||
	    device_property_read_u32_array(dev, "key_gpios", key_gpios, SIDE_COUNT)) {
		printk("pdev: can't read led_gpios/key_gpios\n");
		ret = -ENODEV;
		goto err9;
	}

	io_base = (unsigned long)ioremap(io_phy_base, io_phy_size);
	if (io_base == 0) { ret = -EIO; goto err9; }
	rio_base = (unsigned long)ioremap(rio_phy_base, rio_phy_size);
	if (rio_base == 0) { ret = -EIO; goto err6; }
	pads_base = (unsigned long)ioremap(pads_phy_base, pads_phy_size);
	if (pads_base == 0) { ret = -EIO; goto err7; }

	for (i = 0; i < SIDE_COUNT; i++) {
		struct side_t *s = &side[i];

		s->led_gpio = led_gpios[i];
		s->key_gpio = key_gpios[i];
		s->key_event = 0;
		s->blinking = 0;
		s->last_jiffies = jiffies;
		spin_lock_init(&s->lock);
		init_waitqueue_head(&s->wq_key);
		INIT_DELAYED_WORK(&s->blink_work, blink_work_fn);

		led_init(s->led_gpio);
		led_set(s, 0);
		key_interrupt_init(s->key_gpio);

		s->irq = platform_get_irq(pdev, i);
		if (s->irq <= 0) {
			printk("pdev: can't find IRQ %d\n", i);
			ret = -ENODEV;
			goto err8;
		}
		if (request_threaded_irq(s->irq, key_hard_isr, key_thread_fn, 0, "my_key", s)) {
			printk("pdev: IRQ %d is not free\n", s->irq);
			ret = -EIO;
			goto err8;
		}
		printk("pdev: side %d: LED GPIO%d, KEY GPIO%d, IRQ %d\n", i, s->led_gpio, s->key_gpio, s->irq);
	}
	irq_enabled = 1;

	return 0;
err8:
	while (--i >= 0)
		free_irq(side[i].irq, &side[i]);
	iounmap((void *)pads_base);
err7:
	iounmap((void *)rio_base);
err6:
	iounmap((void *)io_base);
err9:
	cdev_del(my_cdev);
err1:
	unregister_chrdev_region(devt, device_minor_count);
err0:
	return ret;
}

static int driver_remove(struct platform_device *pdev)
{
	int i;

	printk("pdev: device_exit\n");

	for (i = 0; i < SIDE_COUNT; i++) {
		free_irq(side[i].irq, &side[i]);
		blink_stop(&side[i]);
	}
	irq_enabled = 0;

	iounmap((void *)pads_base);
	iounmap((void *)rio_base);
	iounmap((void *)io_base);

	cdev_del(my_cdev);
	unregister_chrdev_region(devt, device_minor_count);

	return 0;
}

static struct platform_driver my_platform_driver = {
	.probe          = driver_probe,
	.remove         = driver_remove,
	.driver         = {
		.name   = DEVICE_NAME,
		.owner  = THIS_MODULE,
		.of_match_table = my_pdev_of_match,
	},
};

static int __init platform_device_init(void)
{
	printk("pdev: platform_device_init\n");
	return platform_driver_register(&my_platform_driver);
}

static void __exit platform_device_exit(void)
{
	printk("pdev: platform_device_exit\n");
	platform_driver_unregister(&my_platform_driver);
}

module_init(platform_device_init);
module_exit(platform_device_exit);

MODULE_LICENSE("GPL");
