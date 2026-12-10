#ifndef APP_COMMON_H
#define APP_COMMON_H

/* 장치 파일 (major 120) */
#define DEV_PDEV_L   "/dev/mypdev0"   /* 좌: KEY1 + LED1 (방향지시등 1번) */
#define DEV_PDEV_R   "/dev/mypdev1"   /* 우: KEY2 + LED2 (방향지시등 2번) */
#define DEV_HCSR04   "/dev/myhcsr04"
#define DEV_BUZZER   "/dev/mybuzzer"

#define SIDE_LEFT    0
#define SIDE_RIGHT   1

/* 속도/거리 기준 */
#define SPEED_CRUISE 60     /* 기본 속도 */
#define DIST_SLOW    100    /* 이 거리(cm) 이상이면 60, 이하면 감속 시작 */
#define DIST_STOP    20     /* 이 거리 이하면 속도 0 */
#define DIST_WARN    60     /* 부저 느린 주기 시작 */
#define DIST_DANGER  30     /* 부저 빠른 주기 시작 */
#define DIST_MIN_CM  2
#define DIST_MAX_CM  400

/* 주기/횟수 */
#define MEASURE_MS   100    /* 초음파 측정 주기 */
#define FILTER_N     5      /* 이동평균 개수 */
#define LOOP_MS      100    /* 메인 루프 주기 */
#define PRINT_MS     500    /* 상태 출력 주기 */
#define BLINK_SEC    3      /* 깜빡이 3번 (0.5초 켜짐 + 0.5초 꺼짐) */
#define TURN_SEC     3      /* 회전 구간 */
#define BEEP_SLOW_MS 1000
#define BEEP_FAST_MS 300
#define BEEP_HZ      2000
#define FAULT_LIMIT  5      /* 연속 측정 실패 횟수 -> 고장 알림 */

enum state_t { ST_STRAIGHT, ST_BLINK, ST_TURN };

#endif
