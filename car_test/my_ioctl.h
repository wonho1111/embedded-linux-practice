#include <linux/ioctl.h>

#define MY_IOCTL_MAGIC 'k'

/* pdev (LED + KEY) */
#define MY_IOCTL_CMD_IRQ_EN          _IO(MY_IOCTL_MAGIC, 6)
#define MY_IOCTL_CMD_IRQ_DIS         _IO(MY_IOCTL_MAGIC, 7)
#define MY_IOCTL_CMD_LED_BLINK_START _IO(MY_IOCTL_MAGIC, 10)
#define MY_IOCTL_CMD_LED_BLINK_STOP  _IO(MY_IOCTL_MAGIC, 11)

/* buzzer */
#define MY_IOCTL_CMD_BUZZER_ON       _IOW(MY_IOCTL_MAGIC, 8, int)
#define MY_IOCTL_CMD_BUZZER_OFF      _IO(MY_IOCTL_MAGIC, 9)

/* hcsr04: echo 왕복 시간(us) */
#define MY_IOCTL_CMD_GET_DIST        _IOR(MY_IOCTL_MAGIC, 12, int)
