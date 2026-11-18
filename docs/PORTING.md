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
mapbarber_app    Qt 6 Widgets + VTK 화면, 편집기, 패널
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
| scene 386, chunk_view 224, gizmo 357, ruler | app/render | VTK, `vtkPointGaussianMapper`, 스칼라 + 색표 |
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
| P3c 추적 | 자동 3D 박스 라벨링 (tracking.py) | golden 일치 |
| P4 화면 | Qt 6 + VTK 뷰, 세 편집기, 라벨링 패널, 타임라인 | 154 프레임 표시 ≤ 1 s, 전체 ≤ 550 MiB |
| P5 마무리 | CLI, 패키징, 문서, 파이썬과 나란히 비교 | 파이썬 GUI 테스트 시나리오를 C++ 에서 재현 |

## 6. 결정

1. **Qt 6 (2026-11-18 결정).** 시스템 VTK 9.1 은 Qt5 용이라, 화면 단계(P4) 전에 `qt6-base-dev` 를 설치하고(sudo 필요) VTK 9.3 이상을 Qt6 로 소스 빌드한다. P1~P3 는 Qt 가 필요 없다.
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

## 11. 위험

| 위험 | 대응 |
|---|---|
| 메모리 오류 (해제 후 사용, 범위 밖) | RAII 규칙, `span`, ASan/UBSan 기본 빌드, 퍼징 |
| 파이썬과 동작이 미묘하게 다름 | golden 테스트, 바이트 비교 |
| mmap 한 파일이 열린 동안 바깥에서 바뀜 | 열 때 크기·수정 시각 기록, 저장은 항상 새 파일 후 교체(safeio 와 같은 방식) |
| float32 정밀도 | 프레임·청크 원점 double, 큰 좌표 데이터에서 테스트 |
| GPU 메모리 | VTK 버퍼 크기도 Ledger 의 render 범주로 기록, 화면 밖 청크는 내림 |
