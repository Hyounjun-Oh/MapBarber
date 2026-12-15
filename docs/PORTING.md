# MapBarber C++ 포팅 계획

파이썬 버전(`~/mapbarber`, v1.1)은 그대로 유지하며 기준 구현으로 쓴다. 이 저장소는 그것과 별개인 C++ 구현이다. 메모리 설계는 [MEMORY.md](MEMORY.md).

## 1. 언어: C++ (C# 아님)

| 기준 | C++20 | C# (.NET 8) |
|---|---|---|
| 지금 쓰는 라이브러리 | Qt·VTK 가 원래 C++ — PySide6·vtk 파이썬 호출을 원래 API 로 옮기면 됨 | VTK 는 상용 ActiViz 로만, Qt 는 비공식 바인딩. 3D 뷰를 OpenTK / Silk.NET 로 새로 짜야 함 |
| 로봇 생태계 | OctoMap, PCL, nanoflann, Eigen, ROS 2 (rclcpp) 모두 C++ — 이 PC 에 대부분 설치됨 | OctoMap·PCL 바인딩 없음, ROS 2 는 비주류 rcldotnet |
| 메모리 제어 | 배치·정렬·mmap·할당기·해제 시점을 직접 정함, GC 멈춤 없음 | GC 가 안전하지만 수 GB 배열은 LOH·GC 멈춤 문제 → 결국 NativeMemory 로 수동 관리 |
| 메모리 안전 | 직접 지켜야 함 → RAII 규칙 + ASan/UBSan/LSan + 퍼징으로 보완 | 기본 제공 |
| 개발 속도 | 느림 | 빠름 |
| 이 PC | g++ 13, CMake 3.28, Eigen, nanoflann, OctoMap, VTK 9.1, Qt5, Catch2 설치됨 | .NET 미설치 |

메모리를 정밀하게 다뤄야 하고, 렌더링·로봇 라이브러리가 모두 C++ 라서 **C++** 로 간다. C# 이 나은 경우는 Windows 전용 앱이고 3D 뷰를 새로 만들 각오가 있을 때뿐이다.

## 2. 구조

```
mapbarber_core   데이터·파일·알고리즘. Qt / VTK 없음 → 화면 없이 테스트, ROS 2 노드에서도 사용
mapbarber_app    Qt 6 Widgets + 직접 쓴 OpenGL 3.3 화면, 편집기, 패널
mapbarber_cli    명령행 (--info, 정리, 변환)
```

파이썬의 `label_tools.py`(2,817 줄)는 로직과 UI 가 섞여 있다. 포팅하면서 **LabelSession**(박스 저장소, 자동 라벨링 실행, 내보내기: core)과 **LabelPanel**(위젯: app)로 나눈다.

## 3. 모듈 대응

| 파이썬 (줄 수) | C++ 위치 | 대체 |
|---|---|---|
| formats 551, safeio, loss | core/io | PCD·PLY·bin·xyz·npy 직접 구현, LAS 는 LASzip (선택) |
| octree 373 | core/io | **liboctomap 1.9.7** 로 .bt/.ot 읽기·쓰기만, 메모리에는 압축 키(8 B/복셀) |
| voxels 356, convert, grid 362 | core/maps | 정렬된 u64 키 또는 open-addressing 해시 |
| cloud (필터) | core/cloud | **nanoflann** (cKDTree 대체), TBB 병렬 |
| labels 835 | core/labels | 연결 요소 = union-find (scipy csgraph 대체), yaml-cpp |
| boxes 181, tracking 501 | core/boxes | **Eigen** (point-to-plane ICP) |
| frames 430, datasets 205, kitti 454, nuscenes 406, argoverse | core/datasets | mmap 리더, nlohmann/json, Arrow C++ 는 선택 |
| export | core/export | |
| i18n + locales/*.json | core/i18n | **같은 JSON 파일을 그대로 공유** |
| app 711, widgets 378, timeline 248, measure_panel 183, icons 847 | app | Qt 6 Widgets, 아이콘은 SVG 파일로 |
| cloud_editor 1,204, voxel_editor 1,109, grid_editor 576 | app | |
| scene 386, chunk_view 224, gizmo 357, ruler | core/view (카메라), app/render | OpenGL 3.3 직접 (VTK 없음), 색은 셰이더의 색표 |
| __main__ 189 | cli | |

파이썬 14,828 줄 + 테스트 4,670 줄. C++ 은 대략 두 배 분량으로 본다.

## 4. 같은 결과 보장 (parity)

- 파이썬 버전이 **정답 생성기**: `tools/make_goldens.py` 가 `~/mapbarber` 패키지로 작은 합성 입력과 기대 출력(라벨 파일, 박스, KITTI/nuScenes 출력, 복셀 키…)을 `tests/golden/` 에 쓴다. C++ 테스트가 같은 입력으로 같은 출력을 내야 통과.
- 결정적인 파일 출력(KITTI 줄, SemanticKITTI `.label`, .bt 왕복)은 **바이트 단위로 같아야** 한다.
- 실제 데이터(KITTI, nuScenes)는 저장소에 넣지 않는다: 측정 도구와 수동 비교에만 쓴다.

## 5. 단계

| 단계 | 내용 | 끝났다는 기준 |
|---|---|---|
| P0 준비 ✔ | 언어 결정, 파이썬 실측, CMake·ASan 빌드, 메모리 부품, 측정 도구 | 테스트·ASan 통과, MEMORY.md 의 숫자 ✔ |
| P1 코어 입출력 ✔ | 점 파일·라벨 파일·박스 JSON·safeio, KITTI/SemanticKITTI 시퀀스(mmap), OctoMap 입출력, 정답 생성기 | golden 일치 ✔, 154 프레임 311 MiB ✔ |
| P2 코어 알고리즘 ✔ | 복셀·격자·변환, 필터, 연결 요소, 스마트 선택, 박스 맞춤, 프레임별 KD-tree | golden 일치 ✔, 실제 프레임에서 파이썬과 같은 결과 ✔ |
| P3a KITTI 데이터셋·내보내기 ✔ | 클래스 대응·원래 값 보존, KITTI object/tracking/raw 읽기·쓰기, SemanticKITTI·OpenPCDet, 표준 내보내기 | golden 일치 ✔, 실제 154 프레임 내보내기 932 파일 일치 ✔ |
| P3b nuScenes ✔ | nuScenes 읽기·쓰기, npz(zip)·MD5, 표준 내보내기의 nuScenes (AV2 는 Arrow C++ 가 없어 보류) | golden 일치 ✔, 실제 154 프레임 1,409 파일 일치 ✔ |
| P3c 추적 ✔ | 자동 3D 박스 라벨링 (tracking.py + 편집기의 track_boxes / track_again) | golden 일치 ✔, 실제 100 프레임 박스 395 개·점 라벨 1,231 만 개 일치 ✔ |
| P4a 보기 ✔ | Qt 6 창 + OpenGL 뷰, 점 파일·프레임 폴더·데이터셋 열기, 타임라인, 색 기준, 클래스 목록, 3D 박스 | 154 프레임 표시 ≤ 1 s ✔ (0.3 s), 전체 ≤ 550 MiB ✔ (142 MB + 그래픽 333 MB) |
| P4b 라벨링 ✔ | 선택·붓·스마트 선택, 라벨·물체·박스 편집, 실행 취소, 저장·복구 사본, 자동 3D 박스 버튼 | 파이썬과 같은 조작에 같은 라벨 ✔ (34 단계) |
| P4c-1 검수·내보내기 ✔ | 내보내기 창, 어긋난 라벨·조각·빈틈, 프레임 사이 제안·충돌, 벗어난/남은 점, 라벨 불러오기, 자 | 파이썬과 같은 결과 ✔ |
| P4c-2 복셀 맵 ✔ | .bt/.ot/.npz 편집기(편집·라벨링 모드), 점 → 복셀 변환 | 파이썬과 같은 맵 ✔ (47 단계) |
| P4c-2b 포인트 편집 ✔ | 점 지우기, 잡음·솎기·지면 필터, 상자·슬라이스·표시 범위, 클라우드 저장 | 파이썬과 같은 클라우드 ✔ (27 단계, 파일 6 종 바이트 일치) |
| P4c-3 2D 격자·탭 ✔ | .yaml/이미지 편집기, 점 ↔ 복셀 ↔ 격자, 여러 문서, 복셀 → 원래 점 | 세 편집기 모두 |
| P5 빠진 기능 ✔ | Argoverse 2 (자체 feather 읽기), LAS/LAZ, .npz 점, 명령줄, 라벨링·프레임·파일 기능 23 가지, 복셀·격자 복구 사본 | golden 일치 ✔ (명령 52 개의 출력·파일, LAS 21 개, feather 4 종) |

## 6. 결정

1. **Qt 6 (2026-11-18 결정), 화면은 OpenGL 로 직접 (2026-12-14 결정).** VTK 는 쓰지 않는다: 시스템 VTK 9.1 은 Qt5 용이라 몇 GB 를 들여 새로 빌드해야 하고, 직접 그리면 스캔 파일의 바이트를 그대로 그래픽 카드에 올릴 수 있다. 필요한 것은 OpenGL 3.3 뿐이다. 코어와 테스트는 Qt 없이 빌드된다.
2. **설치할 도구** (sudo 필요, 미정): `clang clang-tidy` (퍼징·정적 분석), `ninja-build`, `heaptrack`, `valgrind`.
3. **저장소** (미정). 지금은 로컬 폴더(`~/mapbarber-cpp`). 원격 저장소·라이선스(MIT 유지?)는 정해지면 만든다.

## 7. P1 결과 (2026-11-18)

| 항목 | C++ | 파이썬과 비교 |
|---|---|---|
| 점 파일 | PCD (ascii/binary, 배열 필드, 정렬형, viewpoint), PLY (ascii, binary LE/BE, 다른 요소), XYZ/TXT/CSV (색, 열 이름), KITTI `.bin` (4·5·3 칸), NPY | 16 개 입력의 값 일치, 6 가지 출력 + 라벨 포함 PCD **112 개 파일 바이트 일치** |
| 라벨 파일 | `.label`, `.npy`, `.txt` 읽기, `.label` 쓰기, 파일 안 label/instance 필드 | 값·바이트 일치 (넘치는 값의 감김 포함) |
| 안전 저장 | `.이름.part.확장자` 에 쓰고 교체, 실패 시 원본 그대로 | 같은 규칙 |
| 시퀀스·pose | KITTI odometry (calib `Tr` 변환), KITTI raw (oxts + imu→velo), TUM·CSV 헤더·4×4, 시각 보간, 자연 정렬, 라벨 경로 | 합성 5 종 일치, **실제 KITTI 0005 154 pose 차이 ≤ 5×10⁻¹⁰ m** |
| OctoMap | liboctomap 로 .bt/.ot (OcTree, OcTreeStamped, ColorOcTree) 읽기, 잘린 파일 거부, .bt 쓰기 | 지도 4 종 셀 일치, **.bt 출력 바이트 일치** |
| 박스·클래스 | `boxes/*.json` (원래 값 유지, 고친 값만 새로), `labels.yaml` (프리셋, 색, 역할, SemanticKITTI 설정) | 바이트 일치 |
| 메모리 | 154 프레임 매핑 + 월드 좌표 편집 상태 | **311 MiB** (파이썬 2.1 GB), 0.12 s |

테스트 19 개, 검사 1,908 개 — ASan/UBSan 빌드와 Release 빌드 모두 통과, 경고 0.

**아직 없는 것 (다음 단계에서):** `.npz` (라벨 사이드카·점 묶음, zlib 필요), LAS/LAZ (LASzip 필요), OctoMap 의 빈 공간·값·색을 보존한 채 다시 쓰기 (P2 의 복셀 지도와 함께).

**찾은 파이썬 버그:** 파일 이름이 `1.5e3` 처럼 생기면 `frames.name_time` 이 `float("1.5.3")` 로 예외를 낸다. C++ 은 "시각 없음"으로 처리한다.

## 8. P2 결과 (2026-11-18)

| 항목 | C++ | 파이썬과 비교 (합성 거리 장면 3.4 만 점) |
|---|---|---|
| k-d tree | nanoflann, 메모리는 Ledger 의 index 범주 | cKDTree 와 같은 이웃·반경 규칙 |
| 복셀·격자 | voxelize, point_keys, voxels_to_grid, grid_to_voxels (회전 원점) | 키·칸 일치 |
| 필터 | 통계적 이상점, 희소 점, 솎아내기 | 점 번호 일치 |
| 묶음 | 연결 요소(번호까지), 작은 묶음, 투표, 평면 선택, 표면 법선 | 일치 (법선 굽힘 1e-9) |
| 지면 | 높이 지도(거리 변환·중앙값 필터·경사 제한), 지면 판정 | 높이 1e-9, 판정 일치 |
| 스마트 선택 | 물체 모드 전체 (지면 분리 → 굽힘에서 멈추는 연결 → 발 붙이기) | 차·사람·기둥 시작점 모두 같은 점 집합 |
| 박스 | heading, body, 견고한 맞춤, 주축 맞춤 | 1e-9 일치 |

**실제 프레임 (KITTI 0005 0번, 12.3 만 점, 사용자가 라벨한 물체 15 개):** 개수·스마트 선택 15 개·박스 15 개가 파이썬과 모두 같다. 시간 0.28 s 대 0.73 s (2.6 배), 프레임 하나 처리에 Ledger 최고 2.8 MiB. 도구: `tools/p2_run`, `bench/python_baseline/p2_run.py`.

테스트 25 개, 검사 2,057 개 — ASan/UBSan, Release 모두 통과.

**아직 없는 것:** 스마트 선택의 면(surface, `grow`) 모드, 검수 도구(disagreeing, suggest, transfer, conflicts), 복셀 편집 구조(KeySet, VoxelMap, VoxelLabels). P3 의 데이터셋·내보내기·추적과 함께 옮긴다.

## 9. P3a 결과 (2026-11-18)

| 항목 | C++ | 파이썬과 비교 |
|---|---|---|
| 클래스 대응 | `labels/concepts` — CONCEPTS 표, target_name, Resolver, 원래 값 보존(untouched, boxed) | 이름 13 개 × 4 체계, 해석 결과 일치 |
| 보정 | `frames/calibration` — raw(cam_to_cam·velo_to_cam·imu_to_velo), odometry calib.txt, 별칭 키, 쓰기 | 행렬 값·파일 바이트 일치 |
| 시퀀스 | `Sequence` 에 데이터셋 훅(가상 함수): dataset, title, kitti_calibration, dataset_classes, ground_truth, kept_rows, image_size, labels | 작업 폴더·경로·포즈·보정·박스(원래 값 기록 포함) 일치 |
| KITTI | `datasets/kitti` — object, tracking(`폴더::0000`, oxts 포즈), raw tracklets XML, 카메라↔LiDAR, 2D 상자(근평면 자르기) | label_2·label_02·tracklets·calib 파일 바이트 일치, 손대지 않은 박스는 원본 그대로 |
| 열기 | `datasets/open` — split/join, parts, open_sequence | 찾기·부분 목록 일치 |
| 내보내기 | `export/semantic_kitti` (SemanticKITTI, class_config, OpenPCDet), `export/standard` (편집기의 "표준 형식 내보내기") | 바이트 일치 (poses.txt 만 숫자로 1e-8 이내: numpy/LAPACK 과 Eigen 의 역행렬 마지막 자리 차이) |

**표준 내보내기 실측** (`tools/export_run` 대 `bench/python_baseline/export_run.py`, 비교는 `compare_trees.py`):

| 입력 | 파일 | 결과 |
|---|---|---|
| KITTI object 예제 2 프레임 | 18 | 모두 같음 |
| KITTI tracking 예제 `::0000` 3 프레임 | 26 | 모두 같음 |
| KITTI raw tracklets 예제 3 프레임 | 26 | 모두 같음 |
| 실제 KITTI 0005, 154 프레임, 사용자 박스 14 개 | 932 | 모두 같음 — C++ 1.6 s · 최대 RSS 14 MiB · Ledger 최고 8.3 MiB, 파이썬 2.2 s · 824 MiB (GUI 포함) |

실제 데이터는 사본 폴더(라벨·박스·보정은 복사, 스캔은 링크)에서 돌렸고, 원래 KITTI 폴더에는 새로 생기거나 바뀐 파일이 없다. 내보내기는 프레임 하나씩 읽고 써서 메모리가 프레임 수와 상관없다.

테스트 30 개, 검사 3,056 개 — ASan/UBSan, Release 모두 통과.

**찾은 점:** `split(name)` 이 돌려주는 string_view 가 임시 문자열을 가리키는 실수를 ASan 이 잡았다 (stack-use-after-scope). 이름을 변수로 받아 고쳤다.

## 10. P3b 결과 (2026-11-18)

| 항목 | C++ | 파이썬과 비교 |
|---|---|---|
| 읽기 | `datasets/nuscenes` — 데이터루트·버전 폴더 찾기, `버전/장면` 부분, LIDAR_TOP 키프레임, ego_pose·보정 포즈, 박스(전역→센서), lidarseg, panoptic(.npz), 클래스(색인 번호) | 이름·포즈·박스·원래 값 기록·점 라벨 일치 |
| 메모리 | 큰 표(sample_data, ego_pose, sample_annotation, instance)는 **읽는 동안 걸러** 열린 장면의 레코드만 남긴다 (nlohmann 파서 콜백). 남은 레코드는 Ledger 의 labels 범주에 (JSON 글자 수 × 3 추정으로) 기록 | 파이썬은 버전 표 전체를 캐시 |
| 쓰기 | `nuscenes::Writer` — 점·lidarseg·panoptic 파일은 프레임이 올 때 바로 쓰고 레코드만 남긴다 (파이썬은 모든 프레임의 점을 들고 있다가 끝에 쓴다) | 원본 그대로 다시 쓰면 **모든 파일 바이트 일치**, 수정·다른 데이터는 값 일치 (pose 곱의 마지막 비트만 다름) |
| 부품 | `io/zip` (zip64, deflate — numpy.savez_compressed 와 바이트 일치), `io/md5` (토큰), `labels/boxes` (corners, inside, 쿼터니언), `python_json` 의 ensure_ascii | 바이트 일치 |

**표준 내보내기 (nuScenes 켬):** KITTI object·tracking·raw, nuScenes 장면 2 개 예제 214 파일, 실제 KITTI 0005 154 프레임 **1,409 파일 모두 같음**. C++ 1.6 s, Ledger 최고 9.6 MiB, 파이썬 2.7 s · 1,222 MiB.

RSS 는 53 MiB 로 보이는데, glibc 의 mmap 임계값이 자동으로 커지면서 해제된 프레임 버퍼를 힙에 붙잡아 두기 때문이다 (`MALLOC_MMAP_THRESHOLD_=131072` 이면 16 MiB, 대신 15 % 느림). 프레임마다 다시 쓰는 작업 버퍼로 바꾸는 것은 P4 메모리 정리에서 한다.

테스트 35 개, 검사 3,687 개 — ASan/UBSan, Release 모두 통과.

**찾은 점:** `map[record["token"]] = std::move(record)` 는 C++17 에서 오른쪽(이동)이 먼저라 키를 읽을 때 레코드가 이미 비어 있다. 키를 먼저 꺼내도록 고쳤다.

## 11. P3c 결과 (2026-12-14)

| 항목 | C++ | 파이썬과 비교 |
|---|---|---|
| 추적 핵심 | `algo/tracking` — 박스 겹침(IoU), 표면 맞춤(register), Track (앞 1~2 프레임만 봄, 점수, 옆 물체 제외, 모양이 변하는 물체) | 만든 장면 7 가지: 점 번호·fitness 일치, 자세·박스 1e-6 m 이내 |
| 편집기 흐름 | `labels/auto_boxes` — 손으로 만든 박스에서 앞/뒤로 추적, 고친 박스에서 다시 추적, 점수가 낮으면 제안 | 편집기 코드를 창 없이 돌린 결과(`tools/headless_labeling.py`)와 박스·라벨·제안·개수 일치 |
| 메모리 | 스캔은 매핑한 채로 두고 **찾을 상자 안의 점만** 월드 좌표로 바꾼다 | 파이썬은 모든 프레임을 월드 좌표(float64)로 합친다 |

**실제 데이터** (KITTI raw 2011_09_26_0005 앞 100 프레임, 공식 tracklet 박스를 시작 박스로, 물체 4 개 → 391 프레임분 추적;
`bench/python_baseline/track_start.py`, `track_run.py`, `compare_tracks.py`, `tools/track_run`):
박스 395 개, 점 라벨 12,310,181 개, 제안이 모두 같음 (최대 차이 2e-10 m).

| | C++ | 파이썬 |
|---|---:|---:|
| CPU 시간 | 3.9 s | 23.8 s (BLAS 1 스레드) / 35.0 s |
| 최대 RSS | 295 MiB (그중 190 MiB 는 회수 가능한 스캔 매핑) | 1,577 MiB |
| Ledger 최고 | 93 MiB | |

**의도한 차이 하나:** 파이썬 편집기는 지면을 찾을 때 월드 좌표를 다시 센서 좌표로 되돌려 쓴다. 그 반올림(약 1e-14 m) 때문에
지면 격자 칸 경계에 딱 놓인 점(KITTI 좌표는 1 mm 단위)이 옆 칸으로 넘어가, 100 프레임에서 지면 위 점 712 개의 판정이 바뀐다.
C++ 은 파일의 좌표를 그대로 써서 포즈와 상관없이 결과가 같다. 그래서 편집기 그대로와 비교하면 50 번 프레임부터 박스 85 개가 조금 다르고
(점 라벨 65 개), 파이썬에도 파일 좌표를 주면 (`MAPBARBER_RAW_LOCAL=1`) 전부 같다.

**지면 계산 3.2 배 빨라짐** (100 프레임 CPU 6.3 → 2.0 s, 높이는 비트까지 같음): 7×7 중앙값을 구하는 대신 기준보다 높은 칸이 25 개 이상인지 센다.
경사 완화는 바뀐 행 주변만 다시 계산한다. `KdTree::nearest` 는 k ≤ 32 이면 힙을 쓰지 않는다.

`tracking.align` 은 옮기지 않았다 — 앱 어디에서도 쓰지 않는다. 실행 취소는 화면 단계(P4)에서 붙인다.

테스트 39 개, 검사 7,277 개 — ASan/UBSan, Release 모두 통과.

## 12. P4a 결과 (2026-12-14)

```
./build/release/mapbarber [파일 | 프레임 폴더 | 데이터셋[::시퀀스]]
```

| 부품 | 하는 일 |
|---|---|
| `view/camera` (코어) | 돌리기·옮기기·확대(파이썬의 VTK 조작과 같은 속도), 맞춰 보기, 화면 ↔ 월드. 좌표는 double, 카메라 × 포즈의 곱만 float32 |
| `session/document` (코어) | 열린 파일·시퀀스. 원본 스캔은 매핑한 파일 그대로, 다른 파일은 점당 16 B + 자기 원점 |
| `render/gpu` | 버퍼·텍스처의 소유권과 그래픽 메모리 합계 |
| `render/scene_renderer` | 프레임마다 버퍼 하나, 색은 셰이더에서 색표로 → 색 기준을 바꾸거나 클래스를 숨겨도 점을 다시 올리지 않는다. 깊이 음영(eye-dome lighting), 어디서나 같은 굵기의 선 |
| `viewport`, `timeline`, `main_window` | Qt 창. 번역은 파이썬 버전의 `locales/*.json` 6 개 언어를 그대로 쓴다 |

**실측** (RTX 5060, KITTI 크기의 합성 시퀀스 154 프레임 **20,300,885 점**, `tools/make_large_drive.py`):

| | C++ | 파이썬 (18.7 M 점) |
|---|---:|---:|
| 154 프레임 모두 표시 | **0.26 ~ 0.32 s** | 7.0 s |
| 주 메모리 (RSS) | **142 MB** | 2,403 MB (최고 3,838 MB) |
| 그래픽 메모리 | 333 MB | |
| 한 장 그리기 (모든 점) | 4 ms | |

느린 그래픽에서는 화면을 움직이는 동안 k 번째 점마다만 그린다 (같은 버퍼를 넓은 간격으로 읽는다. 걸린 시간을 재서 k 를 정한다).

**찾은 점**
- NVIDIA 드라이버는 보통 버퍼마다 주 메모리에 사본을 쥐고 있다 (154 프레임에 330 MB). 바뀌지 않는 버퍼(`glBufferStorage`, OpenGL 4.4)로 올리면 없어진다: RSS 450 → 134 MB. 4.4 가 없으면 보통 버퍼를 쓴다.
- 창을 닫을 때 컨텍스트가 이미 사라지는 중인 뷰포트에 신호를 보내던 것을 UBSan 이 잡았다.

테스트: 코어 42 개 + 창 3 개 (실제 마우스·키 이벤트, 카메라로 계산한 픽셀에 점이 그 색으로 그려지는지, 닫은 뒤 주 메모리·그래픽 메모리가 모두 반환되는지) — ASan/LSan/UBSan, Release 모두 통과. 창 테스트는 화면이 필요하다 (Xvfb 가능): `python3 tools/run_tests.py --display :77 build/debug-asan/mapbarber_app_tests`.

## 13. P4b 결과 (2026-12-14)

| 부품 | 하는 일 |
|---|---|
| `session/label_editor` (코어) | 창 없이 동작하는 라벨 편집기: 선택(붓·사각형·스마트·박스 안), 쓰기 규칙(보호·한 클래스만·잠금·숨김), 물체 나누기·합치기, 3D 박스, 제안 확정/버리기, 저장, 복구 사본 |
| 실행 취소 | 바뀐 점만 8 B 씩 기록하는 저널. 박스·클래스도 같은 단계에 들어가고, 자동 추적 전체가 한 단계. 256 MiB 를 넘으면 오래된 단계부터 버린다. 저장한 상태로 되돌아오면 "바뀜" 표시도 사라진다 |
| `labels/auto_boxes` | 편집기와 같은 상태 위에서 동작 (자기 사본 없음) |
| `viewport` | 커서 아래 점은 그래픽 카드가 픽셀마다 적어 둔 점 번호를 읽는다 → 점 개수와 상관없이 즉시. 붓 미리보기도 셰이더에서 |
| `panel`, `main_window` | 파이썬과 같은 구역·단축키·아이콘 (`tools/export_icons.py`)·번역 |

**비교:** 파이썬 편집기의 실제 함수로 34 단계(붓·사각형·스마트 선택 3 가지·보호·잠금·숨김·물체·박스·제안)를 실행하고
(`tools/make_goldens.py`: make_editing), 단계마다 선택·라벨·제안·박스를 비교 → 모두 같음. 끝까지 되돌리기·다시 실행, 저장 파일 바이트도 같음.

**편집 속도** (154 프레임 20,300,885 점): 붓 0.9 ms · 사각형(앞쪽 층만) 85 ms · 1,800 만 점 라벨 161 ms · 되돌리기 27 ms. 모두 화면에 띄운 상태의 주 메모리 149 MB.

**파이썬과 일부러 다르게 한 것**
- 새 물체 번호는 화면의 프레임이 아니라 **시퀀스 전체**에서 안 쓰는 번호를 준다. 파이썬은 화면 밖 프레임의 다른 물체와 번호가 겹칠 수 있다.
- 파일 하나를 열어 저장하면 라벨은 옆의 `.labels.npz` 에 쓰고 점 파일은 건드리지 않는다.
- 물체 번호가 65,535 를 넘는 파일은 저장을 거절한다 (화면용 라벨이 16 비트라 잘리기 때문).

**사고 (2026-12-14):** 창 테스트가 문서를 열기 전에 `QDir(window.recovery_folder()).removeRecursively()` 를 불렀다. 빈 경로의 `QDir` 은 현재 폴더라서
프로젝트 폴더가 `.git` 까지 지워졌다. 작업 기록을 다시 실행해 복원했고, 커밋 해시 `26ba958` 이 그대로 다시 나와 커밋된 내용이 같음을 확인했다. 그 뒤로
- 복구 폴더 삭제는 `remove_recovery()` 한 곳에서만, 프로그램의 recovery 폴더 바로 아래 해시 이름일 때만 한다.
- 테스트는 `tools/run_tests.py` 로 돌린다: 빈 임시 폴더에서 시작하고 그 밖에는 쓸 수 없다 (Landlock).

테스트: 코어 47 개(검사 12,136) + 창 4 개(검사 88) — ASan/LSan/UBSan, Release 모두 통과.

## 14. P4c-1 결과 (2026-12-14)

| 기능 | 파이썬 함수 | C++ |
|---|---|---|
| 주변과 다른 라벨, 작은 조각, 프레임마다 다른 라벨 | `labels.disagreeing`, `small_groups`, `conflicts` | `LabelEditor::disagreeing / islands / conflicts` |
| 빈틈에 제안, 다른 프레임에 제안 | `labels.suggest`, `propagate_frames` | `fill_gaps`, `propagate` (전체가 실행 취소 한 단계) |
| 라벨 불러오기 (파일·폴더) | `load_frame_labels` | `import_labels` (길이가 다른 파일은 건너뜀) |
| 벗어난 점, 남은 점 | `_strays`, `_leftovers`, `take_leftovers` | `AutoBoxes::strays / leftovers / take_leftovers` |
| 표준 형식 내보내기 | `export_standard` | `LabelEditor::export_to`: 저장하지 않은 상태 그대로, 프레임 하나씩 |
| 자 | `ruler.py` | 화면의 자 도구 (I), Shift 는 한 축으로 고정 |

**비교:** 파이썬 편집기의 실제 함수로 14 단계를 실행한 기준 (`tools/make_goldens.py`: make_review, `tests/golden/review`) 과 16 프레임 전체의
라벨·제안·박스가 같다. 내보낸 파일은 "저장한 뒤 파일에서 내보낸 것"과 바이트까지 같고, 그 경로는 P3b 에서 파이썬과 비교했다.

**속도** (20,300,885 점): 10 프레임 검수 도구 0.1~0.2 s · 144 프레임에 제안 0.37 s · SemanticKITTI+KITTI 내보내기 0.9 s (RAM 디스크) · 최대 RSS 480 MiB.

**파이썬과 일부러 다르게 한 것:** 내보낼 폴더가 스캔이 있는 폴더이거나 그 위 폴더이면 쓰기 전에 거절한다.

**같이 고친 것**
- 오래 걸리는 작업이 프레임을 바꾸는 동안 자동 복구 사본·통계 타이머가 같은 프레임을 읽을 수 있었다 → 작업이 끝난 뒤로 미룬다.
- 박스를 고르고 "박스 안 포인트 선택" 뒤 Delete 를 누르면 점의 라벨이 아니라 박스가 지워졌다 → 마지막에 고른 것에만 적용한다.
- 클래스를 추가한 단계를 되돌려도 "바뀜"으로 남았다 → 클래스 목록도 상태 번호로 추적한다.

**아직 없는 것:** 한 프레임에만 칠하기, 이 클래스만 보기, 라벨만 따로 저장, CSV 박스 내보내기, LAS, AV2.

테스트: 코어 49 개(검사 13,628) + 창 5 개(검사 419) — ASan/LSan/UBSan, Release 모두 통과.

## 15. P4c-2 결과 (2026-12-14)

| 부품 | 하는 일 |
|---|---|
| `maps/octree_io` | .bt/.ot 를 노드 순서 그대로 읽고 쓴다 (포인터 트리 없음). 빈 공간·점유 값·색을 보존. **liboctomap 의존성은 테스트에만 남았다** |
| `maps/key_set` | 64³ 청크 안의 8³ 비트 블록. 넣기·빼기·묻기가 맵 크기와 상관없음. 복셀당 약 1.5 B (파이썬 청크 배열 4 B) |
| `maps/VoxelLabels` | 복셀 클래스: 투표·파일에서 온 바탕 + 사람이 고친 것 |
| `session/voxel_editor` (코어) | 보이는 범위·슬라이스, 커서 판정, 붓·사각형·상자·고립 덩어리·스마트 선택, 편집·라벨, 실행 취소, 저장 |
| `session::VoxelBuilder`, `restore_points` | 점 → 복셀(프레임 하나씩, 투표), 고친 맵 → 원래 점 |
| `voxel_page`, 렌더러 | 보이는 면만 8 B 씩 그래픽 카드로. 상자·슬라이스는 화면의 화살표를 끌어 조절 |

**비교** (`tools/make_goldens.py`: make_voxels, `tests/golden/voxels`)
- 고친 뒤 쓴 .bt/.ot 10 개가 파이썬 파일과 바이트까지 같고, liboctomap 이 같은 셀을 읽는다.
- 파이썬 편집기의 실제 함수로 한 편집·라벨링 47 단계에서 맵·선택·라벨이 모두 같고, 커서 판정 168 곳도 같다.
- 점 → 복셀 투표와, 고친 맵 → 점 복원이 같다.

**속도** (복셀 6,929,024 개, 5 cm, RTX 5060)

| | C++ | 파이썬 |
|---|---|---|
| 파일 열기 (창 없이) | 0.33 s, 최대 113 MiB | 1.5 s, 최대 844 MiB |
| 작은 덩어리 찾기 | 1.3 s | 2.8 s |
| 저장 | 0.58 s | 0.9 s |
| 화면에 다 보이기까지 | 0.9 s, 한 장 13 ms, 그래픽 118 MB | - |
| 커서 판정 / 붓 9 칸 지우기 | 0.02 ms / 0.03 ms | - |

**파이썬과 일부러 다르게 한 것**
- 파이썬은 먼 청크를 거친 블록으로 바꿔 그린다 (LOD). C++ 는 보이는 면만 그리면 충분히 빨라 항상 원래 해상도로 그린다.
- 자르기 면에서 속이 비어 보이지 않게, 잘린 자리의 면도 그린다.
- 라벨을 모두 지우고 저장하면 옆의 복셀 라벨 파일도 지운다. 파이썬은 남겨서 다시 열면 지운 라벨이 되살아난다.
- 점 → 복셀은 메모리 안의 새 문서가 아니라 파일로 만든 뒤 연다 (탭이 생기기 전까지).

**아직 없는 것:** 복셀 → 2D 격자, 고친 맵을 원래 점에 되돌리는 버튼(코어에는 있음), 새 맵 만들기, 복셀 맵의 복구 사본, LAS.

테스트: 코어 56 개(검사 30,654) + 창 6 개(검사 488) — ASan/LSan/UBSan, Release 모두 통과.

## 16. P4c-2b 결과 (2026-12-14)

| 부품 | 하는 일 |
|---|---|
| `Frame::removed` | 지운 점은 1 비트 표시일 뿐이다. 점 데이터는 그대로이고, 되돌리기는 점 번호(4 B)만 기록한다 |
| `Document::records / moved` | 저장할 때만 원본을 다시 읽어 남은 점의 **모든 필드**를 쓴다. 저장 뒤에도 되돌릴 수 있게, 파일에서 빠진 점의 레코드만 메모리에 둔다 |
| `LabelEditor`: `remove`, `outliers`, `sparse`, `surplus`, `ground`, `inside`, `set_clip`, `save_as` | 점 편집. 시퀀스의 프레임은 바꾸지 않는다 |
| `session/clip`, `app/guides` | 상자·슬라이스·표시 범위. 점과 복셀이 같은 코드를 쓴다. 점의 자르기는 그래픽 카드가 한다 |
| 편집 모드 / 라벨링 모드 (Ctrl+L) | 라벨 없는 파일은 편집 모드로, 라벨 있는 파일과 시퀀스는 라벨링 모드로 열린다 |

**비교** (`make_goldens.py`: make_points, `tests/golden/points`): 파이썬 편집기의 실제 함수로 한 27 단계에서 지운 점·선택·보이는 점이 같고,
저장한 .pcd .ply .xyz .csv .bin .npy 가 파이썬 파일과 바이트까지 같다.

**속도** (점 1,000 만 개, 필드 6 개, 260 MB PCD)

| | C++ | 파이썬 |
|---|---|---|
| 열기 | 0.7 s, 최대 501 MiB | 2.6 s, 최대 1,418 MiB |
| 솎기 5 cm | 0.9 s | 9.6 s |
| 이상점 (이웃 16) | 4.0 s | 36.6 s |
| 지면 | 0.7 s | 4.8 s |
| 저장 | 0.8 s | 0.2 s |
| 작업 내내 최대 메모리 | 1.0 GiB | 2.7 GiB |

저장은 파이썬이 빠르다: 전체 표를 메모리에 들고 있어서 원본을 다시 읽지 않는다.

**파이썬과 일부러 다르게 한 것:** 슬라이스·표시 범위로 숨긴 점은 선택에서도 빠진다. 파이썬에서는 선택에 남아 있어서 "선택 삭제"가
숨겨 보호한 점까지 지운다. (파이썬 쪽도 2026-12-14 에 고쳤다: `cloud_editor.refresh`, `selection_back`)

테스트: 코어 59 개(검사 30,926) + 창 7 개(검사 541) — ASan/LSan/UBSan, Release 모두 통과.

## 17. P4c-3 결과 (2026-12-14)

| 부품 | 하는 일 |
|---|---|
| `maps/grid_map` (코어) | map_server 맵 읽기·쓰기, 붓·선·사각형·채우기·잡티·테두리. 되돌리기는 바뀐 칸의 구간만 기록한다 (파이썬은 맵 전체 사본). 고치지 않은 칸은 원본 이미지의 회색 값을 유지 |
| `session::apply_map` | 고친 복셀 맵을 원래 점에 되돌린다: 바꾼 클래스와, 한 파일짜리 클라우드라면 지운 복셀의 점까지. 점 탭에서 한 단계로 되돌릴 수 있다 |
| `app/page.hpp` | 탭 하나가 지켜야 할 틀. `cloud_page`, `voxel_page`, `grid_page` 가 따른다 |
| `app/main_window` | 탭·메뉴·도구 모음·저장 확인만. 메뉴는 맨 위 탭이 할 수 있는 것으로 그때그때 만든다 → 같은 키가 두 뜻을 갖지 않는다 |

**비교** (`make_goldens.py`: make_grids, `tests/golden/grids`): 맵 6 종(음수 표시·raw·16 비트·ASCII 포함) 읽기, 편집 27 단계, 저장한 .pgm 과 .yaml 이
파이썬과 바이트까지 같다. 격자 → 벽, 라벨된 복셀 → 평면도도 같다.

**속도** (격자 1 억 칸)

| | C++ | 파이썬 |
|---|---|---|
| 열기 | 0.30 s | 1.15 s |
| 채우기 | 0.4 ms | 0.52 s |
| 잡티 지우기 | 0.15 s | 0.72 s |
| 저장 | 0.16 s | 1.06 s |
| 전체 화면 한 장 | 6 ms | - |
| 메모리 | 333 MB | 최대 2,346 MiB |

**파이썬과 일부러 다르게 한 것**
- 복셀 → 점은 새 클라우드를 만드는 대신 열려 있는 원래 점 탭에 적용한다. 원래 탭을 닫았으면 쓸 수 없고, 복셀 중심은 "다른 이름으로 저장"으로 점 파일이 된다.
- 이미 열린 파일을 다시 열면 그 탭으로 간다.

**아직 없는 것:** 한 프레임에만 칠하기, 이 클래스만 보기, 라벨만 따로 저장, 박스 CSV, LAS/LAZ, Argoverse 2, 복셀·격자의 복구 사본. → 19 절에서 모두 채웠다.

테스트: 코어 63 개(검사 31,297) + 창 9 개(검사 638) — ASan/LSan/UBSan, Release 모두 통과. ASan 빌드는 1.3 GB 라 디스크가 부족하면
`cmake -S . -B /dev/shm/mapbarber_asan -DCMAKE_BUILD_TYPE=Debug -DMAPBARBER_SANITIZE=ON` 으로 RAM 에 만든다.

## 18. 실행 스크립트와 큰 파일 (2026-12-14)

- `mapbarber.sh`: 없는 것을 설치하고 빌드한 뒤 연다. 시스템 패키지 → 안 되면 `build/tools` 에 micromamba 로 컴파일러·Qt (관리자 권한 불필요, 체크섬 고정).
  빈 시스템에서 시험: Ubuntu 20.04(권한 없음)·22.04·24.04, Debian 12, Fedora 45, Arch, openSUSE. 첫 실행 49~164 초.
- 최소 버전을 낮췄다: g++ 11, CMake 3.22, Qt 6.2. Eigen 5 도 된다. octomap 은 테스트에만 필요. nanoflann 은 `third_party` 에 고정.
- 글꼴이 없는 시스템을 위해 화면 문구에 쓰는 글자만 담은 Noto 글꼴을 넣었다 (`tools/make_fonts.py`, OFL).
- Fedora 45 (g++ 16, Eigen 5) 에서도 코어 테스트 64 개 모두 통과. zlib-ng 는 같은 내용을 다른 바이트로 압축하므로 .npz 는 내용으로 비교한다.
- 큰 파일: 점 109,337,125 개 (1.75 GB .npy) 를 1.7 초에 표시, 최대 3.5 GB, 움직일 때 10 ms.
- 열이 4 개 이상인 .npy 를 행 단위로 읽는다 (넷째 열 = intensity, 그 뒤는 column_5 …). 파이썬은 `reshape(-1, 3)` 이라 거절하거나,
  값의 개수가 3 의 배수면 조용히 잘못 읽었다 → 파이썬도 같은 방식으로 고침 (`formats._array_points`, .npz 포함).

## 19. 파이썬에 있고 C++ 에 없던 것 채우기 (2026-12-15)

화면 문구 중 파이썬은 쓰고 C++ 는 쓰지 않는 61 개를 기계적으로 골라 기능별로 대조했다. 아래가 그 결과로 옮긴 것이다.

**파일 형식**
- **Argoverse 2**: feather (Apache Arrow IPC) 를 직접 읽는다 (`io/feather`, Arrow 라이브러리 없음). 정수·실수(half 포함)·불·글자·사전 인코딩, 여러 배치,
  LZ4·zstd 압축. `datasets/argoverse` 는 파이썬과 같은 자세·점·박스를 낸다. 실제 AV2 데이터는 이 PC 에 없어 pyarrow 가 만든 파일로만 확인했다.
- **LAS/LAZ**: LAS 1.0~1.4, 점 형식 0~10, extra bytes 를 직접 읽고 쓴다 (`io/las`). 필드 이름·타입·순서는 laspy 와 같다. LAZ 는 LASzip 이 있을 때만
  (`laz.cpp` 한 곳). 쓴 파일은 머리말(프로그램 이름·날짜 제외), VLR, 점 레코드 바이트가 laspy 것과 같다. laspy 2.7 은 extra bytes 의 min/max 를
  틀리게 쓰므로 그 값은 비교하지 않는다.
- **.npz 점 파일** 읽기·쓰기.
- 파이썬 버그 둘을 찾아 양쪽에서 고쳤다: N×4 .npy 를 조용히 잘못 읽던 것, 클래스 번호가 LAS 형식의 범위(0~31 / 0~255)를 넘으면 저장이 실패하던 것
  (이제 1 "unclassified" 로 쓴다).

**명령줄** (`cli/commandline`, Qt 없음): `--info`, `-o` 와 정리(`--remove-islands`, `--clear-speckles`, `--remove-outliers`)·변환(`-r`, `--z-band`,
`--empty-free`, `--wall-height`), `--version`. 파이썬 `python -m mapbarber` 의 명령 52 개와 출력 문장·종료 코드·결과 파일(MD5)이 같다. 창 프로그램이
옵션을 보고 창 없이 처리하므로 화면이 필요 없다. Qt 없는 `mapbarber-cli` 도 같이 빌드된다.

**라벨링 화면**: 라벨만 저장(Ctrl+Alt+S), 이 클래스만 보기, 한 프레임에만 칠하기, 박스 내보내기(JSON; 문서에 CSV 라고 적었던 것은 틀렸다),
클래스 대화상자(번호·역할·wins·soft), 클래스 프리셋·불러오기·저장, 머리글 클릭으로 전체 보이기/잠금, 아무 숫자 필드로 색칠, 확정 안 한 제안을 저장할 때
경고, 보호 스위치, 앞쪽 층 깊이 허용값, 마우스 위치와 붓 안 점 수, 색 범례, 클래스 이름이 적힌 적용 버튼, 라벨 비율.

**프레임**: 목록에서 임의 프레임 선택, 고른 박스를 따라가는 시점, 자세 파일 불러오기/없애기, 4 천만 점 넘으면 묻기, 전파 취소.

**자**: 측정을 목록으로 보관 — 하나를 골라 자세히, Σ 로 전부, 하나만 지우기 (세 편집기 모두).

**파일·설정**: 덮어쓸 때 백업(`파일.bak_날짜_시각`, 끌 수 있음), 마지막 폴더 기억, 시작 화면 카드 3 장, 정보 창, Ctrl+N / Ctrl+Shift+N, 툴바의 시점 버튼,
숫자 칸에서도 되는 Ctrl+Z, 여러 파일을 각각 탭으로.

**파이썬에 없지만 넣은 것**: 복셀 맵과 2D 격자의 복구 사본 (1 분마다, 다시 열면 한 단계로 되살림), 이모지 대신 그린 아이콘 (이모지 글꼴이 없는 PC).

**일부러 다르게 둔 것**: 측정은 떠 있는 창 대신 패널의 목록으로 보인다 (Δ 다리는 3D 화면에 그린다). 복셀 → 점은 P4c-3 에 적은 대로.

테스트: 코어 78 개(검사 74,102) + 창 11 개(검사 714) — Release, ASan/LSan/UBSan, LASzip 없는 빌드 모두 통과. 빈 배포판 7 종에서 실행 스크립트 재확인.

## 20. 위험

| 위험 | 대응 |
|---|---|
| 메모리 오류 (해제 후 사용, 범위 밖) | RAII 규칙, `span`, ASan/UBSan 기본 빌드, 퍼징 |
| 파이썬과 동작이 미묘하게 다름 | golden 테스트, 바이트 비교 |
| mmap 한 파일이 열린 동안 바깥에서 바뀜 | 열 때 크기·수정 시각 기록, 저장은 항상 새 파일 후 교체(safeio 와 같은 방식) |
| float32 정밀도 | 프레임·청크 원점 double, 큰 좌표 데이터에서 테스트 |
| GPU 메모리 | `gpu_bytes()` 로 따로 집계해 상태 표시줄에 보임. 화면에 없는 프레임은 내림 |
