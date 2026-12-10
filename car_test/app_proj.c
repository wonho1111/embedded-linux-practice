#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <pthread.h>
#include <sys/ioctl.h>
#include <sys/wait.h>

#include "my_ioctl.h"
#include "app_common.h"

/* ---- 공유 변수 (g_lock으로 보호) ---- */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_key_flag;			/* 키 눌림 메모: 키 스레드가 세트, 메인이 지움 */
static int g_key_side;			/* 눌린 쪽 */
static int g_dist_cm = DIST_MAX_CM;	/* 필터링된 거리: 센서 스레드가 갱신 */

/* ---- 메인만 쓰는 변수 ---- */
static enum state_t g_state = ST_STRAIGHT;
static int g_side;			/* 현재 방향지시 쪽 */
static double g_t0;			/* 방향지시 시작 시각 */
static int g_speed = SPEED_CRUISE;

static volatile int g_run = 1;		/* 시그널 핸들러가 0으로 */

/* ---- 열린 뒤에는 읽기만 ---- */
static int fd_pdev[2];
static int fd_hcsr04;
static int fd_buzzer;
static pid_t wd_pid;
static pthread_t th_key[2], th_sensor, th_buzzer;

static double now_sec(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void sig_handler_exit(int sig)
{
	g_run = 0;
}

static void setup_signals(void)
{
	signal(SIGINT, sig_handler_exit);
}

/* 두 번째 프로세스(watchdog) 실행 */
static void spawn_watchdog(void)
{
	wd_pid = fork();
	if (wd_pid < 0) {
		perror("fork");
		wd_pid = 0;
	} else if (wd_pid == 0) {
		execlp("./watchdog", "watchdog", (char *)NULL);
		perror("execlp");
		_exit(1);
	}
}

static void stop_watchdog(void)
{
	if (wd_pid > 0) {
		kill(wd_pid, SIGTERM);
		waitpid(wd_pid, NULL, 0);
	}
}

static int init_devices(void)
{
	fd_pdev[SIDE_LEFT] = open(DEV_PDEV_L, O_RDWR);
	fd_pdev[SIDE_RIGHT] = open(DEV_PDEV_R, O_RDWR);
	fd_hcsr04 = open(DEV_HCSR04, O_RDWR);
	fd_buzzer = open(DEV_BUZZER, O_RDWR);

	if (fd_pdev[SIDE_LEFT] < 0 || fd_pdev[SIDE_RIGHT] < 0 || fd_hcsr04 < 0 || fd_buzzer < 0) {
		perror("open device");
		return -1;
	}
	return 0;
}

static void close_devices(void)
{
	ioctl(fd_buzzer, MY_IOCTL_CMD_BUZZER_OFF);
	ioctl(fd_pdev[SIDE_LEFT], MY_IOCTL_CMD_LED_BLINK_STOP);
	ioctl(fd_pdev[SIDE_RIGHT], MY_IOCTL_CMD_LED_BLINK_STOP);
	ioctl(fd_pdev[SIDE_LEFT], MY_IOCTL_CMD_IRQ_EN);
	close(fd_pdev[SIDE_LEFT]);
	close(fd_pdev[SIDE_RIGHT]);
	close(fd_hcsr04);
	close(fd_buzzer);
}

/* 키 스레드: 키가 눌릴 때까지 대기했다가 플래그만 세트 */
static void *thread_key(void *arg)
{
	int side = (int)(long)arg;
	char c;

	while (g_run) {
		if (read(fd_pdev[side], &c, 1) == 1) {
			pthread_mutex_lock(&g_lock);
			g_key_flag = 1;
			g_key_side = side;
			pthread_mutex_unlock(&g_lock);
		} else if (errno != EINTR) {
			usleep(100 * 1000);
		}
	}
	return NULL;
}

/* 한 번 측정: 거리(cm), 실패 -1, 범위 밖 -2(버림) */
static int measure_dist_cm(void)
{
	int us, cm;

	if (ioctl(fd_hcsr04, MY_IOCTL_CMD_GET_DIST, &us) < 0)
		return -1;
	cm = us / 58;
	if (cm < DIST_MIN_CM || cm > DIST_MAX_CM)
		return -2;
	return cm;
}

/* 최근 FILTER_N개 평균 */
static int filter_add(int cm)
{
	static int buf[FILTER_N];
	static int cnt, idx;
	int i, sum = 0;

	buf[idx] = cm;
	idx = (idx + 1) % FILTER_N;
	if (cnt < FILTER_N)
		cnt++;
	for (i = 0; i < cnt; i++)
		sum += buf[i];
	return sum / cnt;
}

/* 센서 스레드: 주기적으로 측정해서 g_dist_cm만 갱신 */
static void *thread_sensor(void *arg)
{
	int cm, fail = 0;

	while (g_run) {
		cm = measure_dist_cm();
		if (cm >= 0) {
			cm = filter_add(cm);
			pthread_mutex_lock(&g_lock);
			g_dist_cm = cm;
			pthread_mutex_unlock(&g_lock);
			fail = 0;
		} else if (cm == -1) {
			if (++fail == FAULT_LIMIT && wd_pid > 0)
				kill(wd_pid, SIGUSR1);	/* 센서 고장 알림 */
		}
		usleep(MEASURE_MS * 1000);
	}
	return NULL;
}

static int get_dist(void)
{
	int d;

	pthread_mutex_lock(&g_lock);
	d = g_dist_cm;
	pthread_mutex_unlock(&g_lock);
	return d;
}

/* 부저 스레드: 거리에 따라 주기를 바꿔 울림 */
static void *thread_buzzer(void *arg)
{
	int hz = BEEP_HZ;
	int d, period;

	while (g_run) {
		d = get_dist();
		if (d > DIST_WARN) {
			ioctl(fd_buzzer, MY_IOCTL_CMD_BUZZER_OFF);
			usleep(50 * 1000);
			continue;
		}
		period = (d > DIST_DANGER) ? BEEP_SLOW_MS : BEEP_FAST_MS;
		ioctl(fd_buzzer, MY_IOCTL_CMD_BUZZER_ON, &hz);
		usleep(100 * 1000);
		ioctl(fd_buzzer, MY_IOCTL_CMD_BUZZER_OFF);
		usleep((period - 100) * 1000);
	}
	return NULL;
}

/* 방향지시 시작: 키 무시(IRQ 끄기) + LED 깜빡임 시작 */
static void start_maneuver(int side)
{
	ioctl(fd_pdev[SIDE_LEFT], MY_IOCTL_CMD_IRQ_DIS);
	ioctl(fd_pdev[side], MY_IOCTL_CMD_LED_BLINK_START);
	g_side = side;
	g_state = ST_BLINK;
	g_t0 = now_sec();
}

/* 방향지시 끝: LED 끄고 키 다시 받기 */
static void end_maneuver(void)
{
	ioctl(fd_pdev[g_side], MY_IOCTL_CMD_LED_BLINK_STOP);
	ioctl(fd_pdev[SIDE_LEFT], MY_IOCTL_CMD_IRQ_EN);
	g_state = ST_STRAIGHT;
}

/* 거리로 목표 속도를 정하고 현재 속도를 서서히 맞춤 */
static int calc_speed(int dist, int cur)
{
	int target;

	if (dist >= DIST_SLOW)
		target = SPEED_CRUISE;
	else if (dist <= DIST_STOP)
		target = 0;
	else
		target = SPEED_CRUISE * (dist - DIST_STOP) / (DIST_SLOW - DIST_STOP);

	if (cur < target)
		cur = (cur + 3 > target) ? target : cur + 3;
	else if (cur > target)
		cur = (cur - 3 < target) ? target : cur - 3;
	return cur;
}

static void print_status(int dist)
{
	const char *dir = "직진중";
	int led_on = 0, left_on = 0, right_on = 0;

	if (g_state == ST_TURN)
		dir = (g_side == SIDE_LEFT) ? "좌회전중" : "우회전중";

	if (g_state != ST_STRAIGHT) {
		/* 0.5초 켜짐 / 0.5초 꺼짐 (드라이버와 같은 주기) */
		led_on = ((int)((now_sec() - g_t0) * 2)) % 2 == 0;
		left_on = (g_side == SIDE_LEFT) && led_on;
		right_on = (g_side == SIDE_RIGHT) && led_on;
	}

	printf("------------\n");
	printf("%s\n", dir);
	printf("현재 속도: %d km/h\n", g_speed);
	printf("거리: %d cm\n", dist);
	printf("방향지시등 1번: %s\n", left_on ? "on" : "off");
	printf("방향지시등 2번: %s\n", right_on ? "on" : "off");
	printf("------------\n");
	fflush(stdout);
}

int main(void)
{
	int i, key_flag, key_side, dist;
	double el, last_print = 0;

	if (init_devices() < 0)
		return 1;

	setup_signals();
	spawn_watchdog();

	pthread_create(&th_key[SIDE_LEFT], NULL, thread_key, (void *)(long)SIDE_LEFT);
	pthread_create(&th_key[SIDE_RIGHT], NULL, thread_key, (void *)(long)SIDE_RIGHT);
	pthread_create(&th_sensor, NULL, thread_sensor, NULL);
	pthread_create(&th_buzzer, NULL, thread_buzzer, NULL);

	while (g_run) {
		/* 1) 키 플래그 확인 (직진 중일 때만 받아들임) */
		pthread_mutex_lock(&g_lock);
		key_flag = g_key_flag;
		key_side = g_key_side;
		g_key_flag = 0;
		dist = g_dist_cm;
		pthread_mutex_unlock(&g_lock);

		if (key_flag && g_state == ST_STRAIGHT)
			start_maneuver(key_side);

		/* 2) 경과 시간으로 상태 변경 */
		if (g_state != ST_STRAIGHT) {
			el = now_sec() - g_t0;
			if (g_state == ST_BLINK && el >= BLINK_SEC)
				g_state = ST_TURN;
			if (g_state == ST_TURN && el >= BLINK_SEC + TURN_SEC)
				end_maneuver();
		}

		/* 3) 속도 */
		g_speed = calc_speed(dist, g_speed);

		/* 4) 출력 */
		if (now_sec() - last_print >= PRINT_MS / 1000.0) {
			print_status(dist);
			last_print = now_sec();
		}

		usleep(LOOP_MS * 1000);
	}

	printf("종료합니다.\n");

	for (i = 0; i < 2; i++)
		pthread_cancel(th_key[i]);
	pthread_cancel(th_sensor);
	pthread_cancel(th_buzzer);
	for (i = 0; i < 2; i++)
		pthread_join(th_key[i], NULL);
	pthread_join(th_sensor, NULL);
	pthread_join(th_buzzer, NULL);

	stop_watchdog();
	close_devices();
	return 0;
}
