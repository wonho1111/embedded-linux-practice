#include <stdio.h>
#include <signal.h>
#include <unistd.h>

/* app_proj가 센서 고장 시 SIGUSR1으로 알려 줌 */
static void sigusr1_handler(int sig)
{
	printf("[watchdog] 센서 고장 알림 수신\n");
	fflush(stdout);
}

int main(void)
{
	signal(SIGUSR1, sigusr1_handler);
	printf("[watchdog] 시작 (pid=%d)\n", getpid());
	fflush(stdout);

	for (;;)
		sleep(1);	/* SIGTERM이 오면 기본 동작으로 종료 */

	return 0;
}
