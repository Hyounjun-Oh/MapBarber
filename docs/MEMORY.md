# 메모리 설계

C++ 포팅의 첫째 목표는 같은 데이터를 훨씬 적은 메모리로, 예측 가능하게 다루는 것이다. 이 문서는 파이썬 버전의 실측치, 어디서 메모리가 나가는지, C++에서 지킬 규칙과 목표치를 정한다.

## 1. 파이썬 버전 실측 (2026-11-18)

KITTI raw 2011_09_26_0005, 154 프레임, **18,746,749 점**. 스크립트: `bench/python_baseline/`.

| 단계 (코어, GUI 없음) | 상주 메모리 (RSS) | 증가 |
|---|---:|---:|
| import (numpy, scipy, mapbarber) | 61 MB | |
| 154 프레임 병합 (`Sequence.merge`) | 1,872 MB | +1,809 MB |
| LabelLayer (클래스·물체·제안) | 1,979 MB | +107 MB |
| PointChunks (그리기용 공간 청크) | 2,111 MB | +132 MB |
| cKDTree 전체 점 | 2,542 MB | +431 MB |
| 최고치 (복셀화 중 임시 배열 포함) | **4,112 MB** | |

| GUI (Qt + VTK, 화면 없는 Xvfb) | RSS |
|---|---:|
| 앱 시작 | 321 MB |
| 0번 프레임 표시 | 465 MB |
| 154 프레임 모두 표시 (7.0 s) | **2,403 MB** (점당 약 128 B) |
| 최고치 | 3,838 MB (점당 약 205 B) |

## 2. 파이썬에서 메모리가 나가는 곳 (코드에서 확인)

| 원인 | 점당 바이트 | 위치 |
|---|---:|---|
| 좌표를 float64 로 보관 | 24 | `frames.merge`, `cloud.PointCloud` |
| 레코드 배열이 x y z 를 float32 로 한 번 더 + frame(u4) + intensity | 20 | `frames.merge` |
| 프레임 캐시 64장 (프레임마다 float64 + 레코드) | 병합과 별도로 수백 MB | `frames.CACHED_FRAMES` |
| 병합 중 `vstack` 등 임시 복사 | 순간 2~3배 | `frames.merge`, `convert` |
| 라벨: class u16 + instance u32 + pending bool | 7 | `labels.LabelLayer` |
| alive / selected 를 bool 배열로 | 2 | `cloud`, `cloud_editor` |
| VTK: float32 좌표 12 + RGB 3 + vertex cell (offset·connectivity int64) 16 | 31 | `chunk_view.py` |
| 전체 점 KD-tree | 약 23 | `scipy.spatial.cKDTree` |
| 해제된 메모리를 OS 에 돌려주지 않는 단편화 | 측정치의 차이 | NumPy / glibc |

## 3. C++ 기본 부품 (이미 구현, 테스트 통과)

| 부품 | 역할 |
|---|---|
| `memory::Ledger` | 프로세스 전체에서 우리 버퍼가 쥔 바이트를 범주별(points, labels, index, undo, render, scratch)로 집계. 한도를 걸면 넘는 할당을 `BudgetExceeded` 로 거절하고 아무것도 기록하지 않음. 상태 표시줄·로그용 보고서. |
| `memory::Buffer<T>` | 64 B 정렬, 크기 고정, **이동만 가능**(복사는 `clone()` 으로 드러나게). 할당 전에 Ledger 에 기록, 소멸 때 반환. |
| `memory::BitSet` | 점당 1 비트 상태(alive, selected, pending). bool 배열의 1/8. |
| `memory::MappedFile` | 파일 전체 읽기 전용 mmap (RAII). OS 가 필요할 때 읽고 압박이 오면 버릴 수 있어 Ledger 에 넣지 않음. |
| `io::KittiScan` | `velodyne/*.bin` 을 복사 없이 `span<const KittiPoint>` 로 봄. |

같은 154 프레임에서 C++ 방식(`tools/sequence_memory`):

| 단계 | 익명 메모리 | 파일 매핑 | 시간 |
|---|---:|---:|---:|
| 154 프레임 매핑 (아직 읽지 않음) | 0 MiB | 4 MiB | 0.00 s |
| 모든 프레임의 편집 상태 생성 | **311 MiB** | 290 MiB (회수 가능) | 0.11 s |

편집 상태 = float32 좌표(12 B) + intensity 1 B + class 2 B + object 2 B + 상태 3 비트 = **점당 17.4 B** (파이썬 코어의 병합+라벨+청크 2,111 MB 에 해당하는 부분이 311 MiB). 렌더 버퍼와 공간 인덱스는 아직 포함하지 않았다 — 목표치는 4절.

## 4. 규칙

**소유권**
- `new` / `delete` / `malloc` 을 직접 쓰지 않는다. 큰 배열은 `Buffer<T>`, 객체는 `std::unique_ptr`, 스레드 사이에 넘기는 **변경 불가** 스냅샷만 `std::shared_ptr<const T>`.
- 소유하지 않는 접근은 `std::span` (C++23 이후 `std::mdspan`). 포인터·참조를 객체 수명보다 오래 보관하지 않는다.
- 큰 배열의 복사는 `clone()` 으로만. 함수는 `span` 을 받고 `Buffer` 를 돌려준다(이동).

**배치**
- 좌표는 **float32 + 프레임(또는 청크) 원점 double**. float32 는 원점에서 100 m 이면 약 8 µm 해상도, UTM 같은 큰 좌표는 원점으로 흡수.
- 프레임 번호는 점마다 저장하지 않는다(프레임별 연속 구간).
- 점 상태는 비트, 라벨은 class u16 + object u16 (SemanticKITTI 의 instance 도 16 비트).
- 읽기만 하는 원본은 mmap 으로 보고, 바뀌는 순간에만 복사(copy-on-edit).
- 색은 CPU 에 RGB 로 만들지 않는다: class / intensity 스칼라를 올리고 GPU 에서 색표(LUT)로 칠한다. 점은 스캔 파일의 16 B 를 그대로 올리고 CPU 에는 사본을 두지 않는다 (PORTING.md 12절). 바뀌지 않는 버퍼로 만들어 드라이버의 사본도 없앤다.

**임시 메모리와 한도**
- 한 작업의 임시 배열은 `Category::Scratch` 로 기록하고 작업이 끝나면 함께 해제. 많은 작은 할당은 `std::pmr::monotonic_buffer_resource` 하나로.
- 큰 작업 전에 `Ledger::fits()` 로 확인하고, 안 맞으면 프레임 단위로 나눠(streaming) 처리하거나 사용자에게 알린다 — OS 가 프로세스를 죽이게 두지 않는다.
- KD-tree 는 전체 점이 아니라 **프레임별로 필요할 때** 만들고(LRU, `Category::Index` 한도 안에서), 프레임 사이 질의는 pose 로 변환.
- 실행 취소는 바뀐 점만(u32 번호 + 이전 값) 기록하는 저널, 바이트 상한(예: 256 MiB)을 넘으면 오래된 것부터 버림.

**검증**
- 기본 개발 빌드는 ASan + LSan + UBSan (`cmake --preset debug-asan`). 누수·범위 밖 접근·미정의 동작이 있으면 테스트가 실패한다.
- 파일 읽기 코드는 신뢰할 수 없는 입력이므로 퍼징(libFuzzer, clang 설치 후).
- 메모리 회귀는 `tools/sequence_memory` 같은 측정 도구의 숫자를 CI 에서 비교.
- 프로파일: heaptrack / valgrind massif (설치 필요).

## 5. 목표치

| 상황 (18.7 M 점, 154 프레임 전부 표시) | 파이썬 | C++ 목표 |
|---|---:|---:|
| 코어 편집 상태 | 2,111 MB | **≤ 350 MiB** (실측 311 MiB) |
| + 공간 인덱스 (필요한 프레임만) | +431 MB | ≤ +120 MiB |
| + 렌더 (CPU 쪽 사본) | 약 +600 MB | ≤ +80 MiB (좌표는 GPU 로, 스칼라 1~2 B) |
| 최고치 / 상주 비율 | 1.6 배 | ≤ 1.3 배 |
| 154 프레임 표시 시간 | 7.0 s | ≤ 1 s (데이터 준비 실측 0.11 s) |
