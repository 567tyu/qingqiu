# 青秋（qingqiu）· 本地悬浮工具面板 v14

一套运行在 Android 设备上的**纯本地**悬浮工具面板，通过 SurfaceFlinger overlay 直接绘制，不依赖任何 App。配套的轻量网站后台用于展示状态、管理截图和分发脚本。

> **重要**：本项目为本地工具，**不含**格机/变砖、分区破坏、远程命令下发、脚本加密规避、防录屏隐藏、系统寄生等任何破坏性或隐蔽控制功能。设备端与网站端均已清理相关代码。

## 目录结构

```
qingqiu/
├─ device/                      # 设备端（Android）
│  ├─ qq_v14.sh                 # ★ 成品脚本，直接推到设备执行即可
│  ├─ build.sh                  # 从源码重新构建 qq_v14.sh
│  └─ sfbuild/                  # C++ 面板源码 + Java 音频源码 + 成品 dex
├─ server/                      # 网站后台（Python，零第三方依赖）
│  ├─ main.py                   # 后台服务
│  ├─ version.txt               # 下载的脚本版本标记（v14）
│  └─ imgui_sf.dat              # 对外下载的脚本内容（与 qq_v14.sh 相同）
└─ README.md
```

## 功能一览

| 功能 | 说明 |
|---|---|
| 灰色背景 | 全屏中性灰底，不铺大图 |
| 圆角菜单 | 默认居中、可按住拖动，限制在屏幕内 |
| 图片预览 | 在菜单底部的圆角矩形内显示，不占满屏 |
| 前置摄像头 | 按钮调用系统相机并指定前置 |
| 截图 | 设备端截图，上传后台仅作演示展示 |
| 开机/重启检测 | 读取 `boot_id` 对比，显示累计重启次数 |
| 关机 / 重启按钮 | 合并为一个，执行脚本底部的 `ACTION_SCRIPT` 自定义代码（默认退出） |
| 背景音乐 | Java `MediaPlayer` + `Looper`，编译为 dex，`app_process` 后台播放，不阻塞主程序 |

## 一、设备端用法

前置条件：设备已 root（或可通过 `su` 提权）。

```bash
adb push device/qq_v14.sh /data/local/tmp/qq_v14.sh
adb shell "chmod 755 /data/local/tmp/qq_v14.sh"
adb shell "sh /data/local/tmp/qq_v14.sh"
```

停止面板：

```bash
adb shell "touch /data/local/tmp/qq_stop"
```

后台音乐进程（`app_process` 启动，需单独结束）：

```bash
adb shell "pkill -f com.campanel.Main"
```

### 自定义「关机 / 重启」按钮的动作

编辑 `device/qq_v14.sh` 中的 `ACTION_SCRIPT` 段（脚本底部），写入你自己的 shell 代码。默认内容是退出面板：

```sh
cat > "$D/action.sh" <<'ACTION_SCRIPT'
#!/system/bin/sh
touch /data/local/tmp/qq_stop   # 换成你想执行的命令
ACTION_SCRIPT
```

点击面板上的「关机 / 重启」按钮时，就会执行这段脚本。

### 换一首背景音乐

把你的 mp3 放到 `device/audio.mp3`，然后执行 `./build.sh` 重新打包；或者直接改 `qq_v14.sh` 里 `MP3_B64` 段的内容。

## 二、从源码重新构建

需要：Android NDK r25c、JDK、以及 `dextools/` 下的 `r8.jar` 与 `android.jar`。

```bash
# 1. 准备 dex 构建依赖（一次性）
cd device/sfbuild/dextools
curl -L -o r8.jar "https://maven.aliyun.com/repository/google/com/android/tools/r8/8.2.47/r8-8.2.47.jar"
curl -L -o android.jar "https://maven.aliyun.com/repository/public/com/google/android/android/4.1.1.4/android-4.1.1.4.jar"
cd ../../..

# 2. 构建（NDK 路径按需设置）
cd device
NDK=/path/to/android-ndk-r25c ./build.sh
```

产物为 `device/qq_v14.sh`。构建脚本会依次：编译 C++ 主程序 → 编译 Java 转 dex → base64 封装三段 payload → 校验 sh 语法。

> 仓库里已附带编译好的 `sfbuild/dextools/dexout/classes.dex` 和成品 `qq_v14.sh`，不重新构建也能直接用。

## 三、网站后台部署

零第三方依赖，Python 3 直接运行：

```bash
cd server
python3 main.py                 # 默认监听 0.0.0.0:3000
# 或指定端口：
PORT=8080 python3 main.py
```

然后用浏览器打开 `http://<服务器IP>:3000/`。后台提供的接口：

| 接口 | 用途 |
|---|---|
| `GET /` | 后台页面（状态、截图历史、媒体管理） |
| `GET /api/cmd?a=state` | 状态/截图/文件列表 |
| `GET /api/cmd?a=ver` | 脚本版本号 |
| `GET /api/cmd?a=dl` | 下载脚本（文件名随版本变化：`imgui_sf_v14.sh`） |
| `POST /api/cmd?a=shotbegin/part/end` | 设备端截图上传 |
| `POST /api/cmd?a=shotclear` | 一键清空截图历史 |
| `POST /api/cmd?a=mfilebegin/part/end` | 音乐/图片上传 |
| `GET/POST /api/cmd?a=cfg` | 当前音乐/图片配置 |

如需访问控制，可在反向代理层加一层 token/sharecode 校验；本项目源码默认不做鉴权，请仅部署在可信网络内。

### 同步脚本到后台下载

设备端脚本更新后，把它复制成后台的下载源：

```bash
cp device/qq_v14.sh server/imgui_sf.dat
echo -n v14 > server/version.txt
```

## 四、设计说明

- **Overlay 绘制**：C++ 侧用 `ANativeWindowCreator` 创建 SurfaceFlinger 图层，ImGui `BackgroundDrawList` 自绘，不修改任何系统分区。
- **音频方案**：按 Java `MediaPlayer` 方式实现——`Looper.prepare()` → `MediaPlayer` 异步准备 → `app_process` 后台拉起，`&` 不阻塞主程序。dex 与 mp3 以 base64 内嵌进 sh，运行时释放到 `/data/local/tmp/campanel/`。
- **符号兼容**：`ANativeWindowCreator.h` 优先加载 `/vendor/lib64/libgui.so`，加载后不 `dlclose`，关键函数指针判空，避免函数指针悬空导致的崩溃（这是早期版本启动崩溃的根因，已修复并保留）。
- **构建依赖精简**：最终二进制动态依赖仅 `liblog / libdl / libm / libc`，`libc++` 静态链接，降低缺库导致启动失败的概率。

## 许可

按你的需要自行使用。请勿用于未经授权的设备。
