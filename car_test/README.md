# car_test (반자율주행 시뮬레이션)

## 빌드 (보드에서)
    make

## 장치 파일 (최초 1회)
    make nodes

## overlay 적용 + 모듈 로드 (EX15-01/EX90-xx와 같은 방식)
    sudo dtoverlay my-pdev.dtbo      # 또는 기존에 쓰던 방식 그대로
    sudo dtoverlay my-hcsr04.dtbo
    sudo dtoverlay my-buzzer.dtbo
    sudo insmod pdev_drv.ko hcsr04_drv.ko buzzer_drv.ko  (한 개씩)

※ 기존 EX15-01 overlay(my-pdev)가 올라가 있으면 먼저 제거하고 이 폴더의 것을 사용
   (interrupts 2개, key_gpios, led_gpios가 추가됨)

## 실행
    ./app_proj      (종료: Ctrl-C)

## 단계별 확인 (문제 시 여기서 끊어서 확인)
1. buzzer만: 앱 없이 EX90-02 apptest 방식으로 확인
2. hcsr04만: GET_DIST ioctl 확인
3. pdev: dmesg에서 "side 0/1: LED GPIO.. KEY GPIO.. IRQ" 확인
4. app_proj 실행
