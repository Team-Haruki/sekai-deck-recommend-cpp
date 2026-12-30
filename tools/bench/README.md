# 本地基准与回归工具

引擎的搜索/评估/热路径改动必须用这套工具验证。fixtures 全部本地提供、
**永不提交**（用户数据、masterdata、music metas）。

## 环境

```bash
uv pip install -e .          # 或设置 SEKAI_BENCH_SO_DIR 指向裸 .so 所在目录
export SEKAI_BENCH_MASTERDATA=./haruki-sekai-master/master   # 默认值
export SEKAI_BENCH_MUSICMETAS=../music_metas.json            # 默认值
export SEKAI_BENCH_USERDATA=./collections.suite.json         # 默认值
```

在**仓库根目录**运行（裸 .so 以 `./data` 解析静态数据）。Mongo 导出的
suite（外层是单元素 JSON 列表）会自动解包。活动 ID 从 masterdata 自动
选取最新的马拉松/WL 活动。

## 回归（每次改动必跑）

```bash
# 改动前，用旧代码构建产物固化基线
python tools/bench/regress.py run baseline.json
# 改动后
python tools/bench/regress.py run after.json
python tools/bench/regress.py compare baseline.json after.json   # 期望 ALL-OK
```

判定规则：
- **确定性场景**（固定种子 GA、能跑完的 DFS）必须逐位一致（EXACT-MATCH）。
- **时间预算场景**（DFS_GA / SA / 含 DFS 预热的挑战 GA）内部有墙钟预算，
  代码变快后探索量合法变化，只比较 top 值不劣化（SANITY-OK）。

## RL 质量协议（改动 RL 或其依赖路径时必跑）

方法学来自提交 a3e5bcb：

```bash
DECK_RL_SEED_CACHE_DISABLE=1 python tools/bench/rl_quality.py --ref --calls 2       # 参考最优（宽预算GA）
DECK_RL_SEED_CACHE_DISABLE=1 python tools/bench/rl_quality.py --processes 4 --calls 5
```

门槛：所有调用的 top 值持续命中参考最优（例如 20/20）。注意：
- `DECK_RL_SEED_CACHE_DISABLE=1` 同时关闭内存与磁盘种子缓存，保证各次调用
  互不污染。持久化文件写到 `DECK_RL_SEED_CACHE_FILE` 或
  `$DECK_DATA_DIR/rl_seed_cache.tsv`；`data/rl_seed_cache.tsv` 是运行时
  产物，已 gitignore，不要提交。
- **RL 各阶段预算常数是质量下限**——历史上多次为修质量问题而加预算，
  永远不要为提速削减它们；提速的正确方式是降低预算内的实现开销。
- 冷启动的**同分卡组组成不保证确定**（墙钟截断所致），比值不比卡组列表。

## 延迟矩阵（新旧对比）

```bash
# 旧版：从改动前提交建 worktree 编译
git worktree add /tmp/old_src <旧提交> --detach
cmake -S /tmp/old_src -B /tmp/build_old -DCMAKE_BUILD_TYPE=Release ... && cmake --build /tmp/build_old
ln -s $PWD/data /tmp/build_old/data

SEKAI_BENCH_SO_DIR=/tmp/build_old python tools/bench/bench_matrix.py all   # 旧
python tools/bench/bench_matrix.py all                                     # 新
```

新旧单元在**同一会话内成对运行**以抵消温度/负载漂移；跨会话的历史数据
只做参考不做结论。

## 性能剖析提示

- `pybind11` 会 strip Release 产物；剖析用 `-DCMAKE_BUILD_TYPE=RelWithDebInfo`
  单独构建。macOS 用 `sample <pid>`；`_xzm_free` 内的 `mach_absolute_time`
  是分配器自身的计时，不是应用时钟。
- 基准里务必复用 `DeckRecommendUserData` 对象——按路径传入会每次重新解析
  suite JSON（~35ms），淹没被测信号。
- 已知保持逐位兼容的历史行为：`member < 5` 时结果卡组用队长补位到 5 张
  （分数按补位后的卡组计算）；修复它属于行为变更，需单独评审。

## 引擎并行度

`DECK_ENGINE_THREADS=N` 开启 GA 批量评估的引擎内并行（默认 1 = 完全串行，
行为与历史一致；默认 wasm 构建强制串行，以 `-DSEKAI_WASM_THREADS=ON`
构建的 pthreads wasm 同样支持并行）。设计保证并行与串行**逐位一致**（生成阶段
串行保 RNG 顺序、评估并行、按首次出现顺序串行合并），可直接用
`regress.py compare` 验证。部署时注意与 deck-service EnginePool 的核数
预算相乘不要超订。实测收益集中在大种群 GA（8 线程 best ~1.5×）；RL 生产
路径不受影响。
- `dfs` 路径的 GA 预热不可轻易替换：除垫入剪枝下界外，它还把 DFS 启发式
  剪枝（C 位同色/同组规则等）枚举不到的卡组补进第 2-10 名——尾部名次的
  语义是"剪枝枚举 ∪ 预热发现"。换用其他 warm start（如贪心+1-swap）会
  改变尾名内容（实测 member2 第 3 名 492→490），top-1 不受影响；如需替换
  须作为行为变更单独评审。

## 加固、消毒器与 fuzz

### 发行构建加固

原生构建默认开启 `SEKAI_HARDENING`（wasm 不受影响），CMake 按编译器探测后只加支持的项：
`-fstack-protector-strong`、`-ftrivial-auto-var-init=zero`（MSVC/clang-cl 本身默认 `/GS`）。
实测（Apple clang，xbb-land/time.py dfs/ga/rl/xbb 四场景各 15 次 × 3 轮交错）两者开销都在
噪声内（±2%）。标准库断言 `SEKAI_HARDENING_STDLIB`（libc++ `_LIBCPP_HARDENING_MODE_FAST` /
libstdc++ `_GLIBCXX_ASSERTIONS` / MSVC STL `_MSVC_STL_HARDENING`）实测热路径慢约 4-10%
（xbb +7~11%、dfs WL +3~9%），因此**默认关闭**，需要时 `-DSEKAI_HARDENING_STDLIB=ON`；
消毒器/fuzz 构建总是打开（libc++ 用 extensive 模式）。wheel 经 scikit-build-core 以 Release
走同一份 CMake 默认值；configure 日志里的 `sekai hardening:` 行列出实际生效的参数。
改加固参数时按上文延迟矩阵方法成对对比（`-DSEKAI_HARDENING=OFF` 另建一份）。

### ASan+UBSan / TSan

```bash
cmake -S . -B build/sec-asan -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DSEKAI_SANITIZE=address,undefined -DSEKAI_BUILD_DRIVERS=ON
cmake --build build/sec-asan
ln -sfn $PWD/data build/sec-asan/data
# Python 未插桩，必须预加载消毒器运行时（macOS DYLD_INSERT_LIBRARIES / Linux LD_PRELOAD），
# 脚本自动从构建所用编译器取运行时；不预加载时报 "interceptors not working" 且什么也没测。
# macOS：Homebrew framework 的 bin/python3.x 启动器会丢掉 DYLD_* 变量，要直接用
# .../Python.framework/Versions/3.x/Resources/Python.app/Contents/MacOS/Python
PYAPP=/opt/homebrew/Frameworks/Python.framework/Versions/3.14/Resources/Python.app/Contents/MacOS/Python
tools/sanitize/run_python.sh build/sec-asan $PYAPP -m unittest discover -s tests -p 'test_*.py'
tools/sanitize/run_python.sh build/sec-asan $PYAPP tools/bench/regress.py run /tmp/asan.json
# C++ 驱动：经 JSON 绑定（原生编译的 wasm 绑定）跑代表性场景；不给 fixture 参数时用 fuzz/data 合成数据
build/sec-asan/tools/sanitize/engine_stress --masterdata haruki-sekai-master/master \
  --musicmetas ../music_metas.json --userdata collections.suite.json --threads 2

# TSan：-DSEKAI_SANITIZE=thread 另建 build/sec-tsan，然后
build/sec-tsan/tools/sanitize/engine_stress --threads 4 --phases pool,shared
tools/sanitize/run_python.sh build/sec-tsan $PYAPP tools/sanitize/py_concurrency.py [--fixtures]
```

UBSan 在构建里保持可恢复，运行时以 `halt_on_error=1` 当崩溃处理；尚未修复的已知 UB 登记在
`tools/sanitize/ubsan.supp`（脚本和 CI 默认加载），**修复时同一改动里删掉对应条目**，复现已知
问题时不要带这个文件。

`engine_stress` 的 `pool` 阶段模拟 deck-service EnginePool（每线程一个引擎，用户数据
带首次出现的枚举字符串），`shared` 阶段模拟自由线程 Python / `recommend_batch` /
缓存 userdata（一个引擎一份 userdata 多线程共享，并开引擎内线程）。

### libFuzzer

需要带 libFuzzer 的 clang：macOS 的 Apple clang 没有，用 Homebrew llvm
（`brew install llvm`，路径 `$(brew --prefix llvm)/bin/clang++`，或已装的
`$(brew --prefix llvm@22)`）。

```bash
LLVM=$(brew --prefix llvm)
cmake -S . -B build/sec-fuzz -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_C_COMPILER=$LLVM/bin/clang -DCMAKE_CXX_COMPILER=$LLVM/bin/clang++ -DSEKAI_FUZZ=ON
cmake --build build/sec-fuzz --target fuzz_userdata fuzz_masterdata fuzz_options fuzz_musicmetas fuzz_chart
tools/sanitize/run_fuzzers.sh build/sec-fuzz 300            # 每个 harness 300 秒
build/sec-fuzz/fuzz/fuzz_options <崩溃输入>                   # 复现
```

- 五个 harness：`fuzz_userdata`（userdata JSON）、`fuzz_masterdata`（首字节选文件、
  其余为该文件内容）、`fuzz_options`（options JSON → 绑定校验 → 推荐，`_entry` 字段
  选 music / exact_live / area_items / wl_support / batch 入口）、`fuzz_musicmetas`，
  解析成功后都会跑一次小卡池推荐，让数据流进计算器；`fuzz_chart`（首字节选帧率与抖动、
  其余为 SUS 谱面）只走谱面解析和计分。
- 种子与基础数据全部是 `fuzz/make_seeds.py` 生成的**合成数据**（`fuzz/data`、
  `fuzz/corpus`），改结构后重跑该脚本。**绝不能**把真实 masterdata / music metas /
  用户 suite 放进 `fuzz/`；运行中增长的语料在 `<build>/fuzz-corpus/`，不要提交。
- harness 把 options 的迭代/墙钟类参数封顶（`clampWorkKnobs`）以保证每次执行在毫秒级，
  并跳过 `user_data_file_path`（不让输入挑文件读）。`SEKAI_FUZZ_VERBOSE=1` 打印被吞掉
  的可读错误，用于检查种子是否真的走到了推荐。
- `fuzz/shim/` 是 emscripten 头的原生替身，使 `src/sekai_deck_recommend_wasm.cpp`
  能原生编译进 harness 和驱动；wasm 绑定新增 include 时同步加到
  `fuzz/common/native_binding.h` 的预包含列表。

### clang-tidy

```bash
cmake -S . -B build/tidy -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DCMAKE_CXX_SCAN_FOR_MODULES=OFF
CLANG_TIDY=$(brew --prefix llvm)/bin/clang-tidy tools/sanitize/clang_tidy.sh build/tidy
```

检查集见 `.clang-tidy`（bugprone、cert-err、analyzer core 等，不含风格类）。CI 中不阻塞，
按检查项与 `tools/sanitize/clang_tidy_baseline.txt`（Linux/libstdc++ 下的计数）比较，
修掉存量后用 `--update-baseline` 下调基线。
