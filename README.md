# PC Monitoring 2.0

Windows API 기반 실시간 시스템 자원 모니터링 및 성능 분석 시스템

## 실행 (Windows 10/11, VS Code + MinGW-w64 GCC)

프로젝트 폴더를 터미널에서 열고 다음 명령을 입력한다.

```powershell
gcc -std=c11 -Wall -Wextra -O2 main.c monitor.c analysis.c -o pc_monitor.exe -lpsapi
.\pc_monitor.exe
```

`-lpsapi`는 Windows의 Process Status API 연결 옵션이다. 외부 오픈소스 라이브러리나 API 키, 인터넷은 필요하지 않다. 기존 과제의 '기본 라이브러리' 허용 범위는 담당 교수에게 확인한다.

## 메뉴

1. 현재 상태 측정 및 CSV 저장
2. 1~60회 반복 측정 및 평균·최소·최대·경고 횟수
3. 메모리(Working Set) 사용량 기준 프로세스 상위 10개, PID, 스레드 수
4. 논리 프로세서 수와 시스템 가동 시간
5. 누적 CSV 기록 분석
0. 종료

측정마다 CPU 누적 시간의 1초 차이를 계산한다. 각 측정은 약 1초 이상 걸리며, 화면에 순차 출력한다. CSV에는 로컬 시각, CPU, RAM, 조회 가능한 고정 드라이브 중 가장 높은 저장 공간 사용률을 저장한다. 드라이브별 사용률은 콘솔에 출력하되 CSV에는 각각 저장하지 않는다. 프로그램은 파일 삭제, 프로세스 종료를 수행하지 않는다.

## 파일 구조

- `main.c`: 메뉴, 입력 검증, 반복 모니터링
- `monitor.c`: Windows API 호출, CPU/RAM/디스크 측정, 프로세스 상위 10개 삽입 정렬, 시스템 정보
- `analysis.c`: 상태 판정, 막대그래프, 통계, CSV 저장·분석
- `monitor.h`: 구조체, 열거형, 함수 선언
- `tests/test_analysis.c`: Windows API에 의존하지 않는 통계·CSV 단위 테스트
- `.gitignore`: 실행 파일 및 PC 사용 기록 제외

## 코드 핵심

- CPU 사용률 = (전체 시간 차이 - 유휴 시간 차이) / 전체 시간 차이 × 100. 커널 시간에는 유휴 시간이 포함된다.
- RAM 사용률 = (전체 물리 RAM - 사용 가능 RAM) / 전체 물리 RAM × 100.
- 디스크 사용률 = (사용자 기준 전체 용량 - 사용 가능 용량) / 전체 용량 × 100. 디스크 I/O 활성 시간과는 다르다.
- 프로세스 순위: 상위 10개 구조체 배열에 새 항목을 올바른 위치에 삽입하고 뒤 항목을 이동한다. 같은 RAM 값은 PID 오름차순으로 정렬한다.
- 통계: 누적 합계, 최소, 최대, 개수, 경고 횟수만 저장하므로 전체 기록을 메모리에 적재하지 않는다.

## 경고 기준 (실습용 임의 설정)

| 항목 | CAUTION 이상 | WARNING 이상 |
| --- | ---: | ---: |
| CPU | 70% | 80% |
| RAM | 75% | 85% |
| 디스크 | 80% | 90% |

순간적으로 사용률이 높다고 고장이라는 뜻은 아니다. 경고 횟수는 경고 기준에 해당한 샘플 수이며 별도의 장애 건수는 아니다.

## 한계 및 검증

- 보호된 프로세스 또는 측정 도중 종료된 프로세스는 접근이 실패할 수 있어 제외하고 개수를 표시한다. Working Set은 공유 페이지를 포함하므로 프로세스별 독점 RAM 사용량이 아니다.
- GetSystemTimes는 논리 프로세서가 64개를 초과하는 시스템에서 호출 스레드의 주 프로세서 그룹만 반영할 수 있다.
- CPU 수치는 작업 관리자의 계산 방식이나 측정 시점과 다를 수 있다. GPU, 온도, 네트워크, 프로세스별 CPU 사용률은 포함하지 않았다.
- CSV는 로컬 단일 프로세스 실행을 전제로 한다. 여러 프로그램 인스턴스가 동시에 기록하는 것은 지원하지 않는다.
- Linux GCC에서 통계·CSV 단위 테스트를 진행했다. Windows 전체 빌드 및 실제 API 실행은 아직 확인하지 못했다. 실제 Windows에서 메뉴 1~5와 작업 관리자 비교를 권장한다.

## 공식 문서

- https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getsystemtimes
- https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-globalmemorystatusex
- https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getdiskfreespaceexw
- https://learn.microsoft.com/en-us/windows/win32/toolhelp/taking-a-snapshot-and-viewing-processes
- https://learn.microsoft.com/en-us/windows/win32/api/psapi/nf-psapi-getprocessmemoryinfo
