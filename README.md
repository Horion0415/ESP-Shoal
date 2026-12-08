# ESP-Shoal · 栖流

ESP-Shoal 是一座可以投喂、观察和改造的淡水鱼缸。鱼生活在有深度的空间里，靠近同伴、摆尾转身、躲入沉木后方，也会追逐下沉的饵料。桌面模拟器和 ESP32-S31、ESP32-P4 固件共用一套 C 仿真、一张 GSP 场景和同一套 1024 × 600 RGB565 素材。

![栖流 GSP 鱼缸模拟器](docs/preview.jpg)

[观看真实模拟器录制的短片](docs/aquarium.mp4)

## 先在电脑上养一缸鱼

准备 Python 3（含 venv 和 pip）、Git、CMake 3.22 或更新版本和 C 编译器。在 Linux 上验证了以下入口。首次启动需要联网下载公开的 ESP-GSP 工具和组件，后续构建复用用户缓存。

```sh
git clone https://github.com/Horion0415/ESP-Shoal.git
cd ESP-Shoal
python3 simulator/run.py
```

启动器打开本机浏览器。应用使用公开的 ESP-GSP 1.12.1 模拟器、GSPC 0.13.0 和原生 C 后端。浏览器显示模拟器发送的 GSPF 像素帧，点击经 GSP 指针事件送入仿真。终端按 Ctrl+C 可退出。默认端口 8080 被占用时，使用 `--port 0` 自动选取空闲端口。

**第一个 DIY 实验**：固定随机种子，把默认的 7 尾换成 11 尾，轻点靠近鱼群的位置观察抢食与回游。下次使用相同种子即可重现相同的初始鱼群。

```sh
python3 simulator/run.py --school-size 10 --seed 42 --port 0
```

## 水景和玩法

- **沉木溪谷、河石浅滩、琥珀黑水**各有独立的底景与遮挡图。游在前景和后景的鱼经过同一段沉木时，会产生不同的遮挡关系。
- **六个鱼种**包括红绿灯鱼、樱桃灯、三角灯、蜜丽丽、青铜鼠鱼和熊猫鼠鱼。默认混养，可轮换六组物种主题。底栖鱼近砂床觅食，蜜丽丽游得较慢。
- **FEED**：轻点水中投下四粒饵料。附近的鱼发现食物后会转向、靠近并吞食。
- **KNOCK**：轻敲玻璃，附近的鱼加速避让，逐渐恢复巡游。
- **FORAGE**：45 秒内让鱼群吃到 8 粒饵料。观察它们的位置再投饵。结束后点击水中可再玩一轮。

浏览器下方的三个按钮分别切换造景、鱼群和玩法。触屏使用鱼缸左上方的同三个控制区，显示当前场景、群落和模式。键盘聚焦桌面鱼缸后按 Enter，可在中央互动。

## 在 ESP 上运行

使用 ESP-IDF v6.1.1 和下表对应的屏幕接线。工程已声明 Registry 依赖 `espressif/esp-gsp: "^1.12.1"`，附两个 target 各自的依赖锁。两端均由 GSP 绑定 Canvas 绘制鱼缸，固件将 GSP 输出交给 ESP-LCD 显示。[ESP-GSP 组件](https://components.espressif.com/components/espressif/esp-gsp)

| 目标 | 已适配板型 | 显示 |
| --- | --- | --- |
| `esp32p4` | ESP32-P4 v3.1 + EK79007 | 1024 × 600，双通道 MIPI-DSI，RGB565 |
| `esp32s31` | ESP32-S31-HMI-Series + HX8282 子板 | 1024 × 600，并行 RGB，RGB565 |

激活官方 ESP-IDF 环境，在仓库根目录执行。S31 将 set-target 命令中的 `esp32p4` 换成 `esp32s31`，串口换成自己的端口。

```sh
python -m pip install esp-gsp-tools==0.1.2
idf.py set-target esp32p4
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

工程的分区表为 16 MB Flash 配置提供 `0x7f0000` 字节的 factory 槽位。首次完整烧录会写入项目的 bootloader、分区表和应用。串口监视器支持 `scene`、`stock`、`mode`、`feed 500 180` 和 `startle 500 180`。当前板型轮询 GT911，并提供串口作为另一种输入方式。

## 如何改造

| 你想改什么 | 入口 |
| --- | --- |
| 改数量、速度、群落、避让或进食规则 | [仿真参数与行为](main/shoal.c)，[状态与 API](main/shoal.h) |
| 改视角、透明度、深度遮挡、摆尾或缸内控件 | [RGB565 局部绘制](main/shoal_render.c) |
| 换鱼、做自己的鱼缸背景 | [素材源文件和再生成说明](assets/README.md)，[鱼体图集编译器](tools/pack_fish.py) |
| 改 GSP 场景或桌面体验 | [两端共用的 GSP 场景](scenes/aquarium.json)，[模拟器后端](simulator/backend/aquarium.c)，[浏览器界面](simulator/web/index.html) |
| 接入另一块屏或触控板 | [显示适配](main/shoal_display.c)，[触摸适配](main/shoal_touch.c)，[固件入口](main/app_main.c) |

仿真以 60 Hz 固定步长推进，显示以约 30 FPS 为设计目标。输入、运动和绘制独立；模拟器和芯片的性能分别测量。下列检查覆盖固定种子、进食、挑战、图集长度、全画面与分块绘制一致性，以及前景遮挡。

```sh
cc -std=c11 -O2 -Imain tests/aquarium.c main/shoal.c main/shoal_render.c -lm -o /tmp/shoal-test
/tmp/shoal-test
```

## 许可

项目自有代码和原创素材采用 [Apache-2.0](LICENSE)。ESP-GSP 及其工具由上游分发，适用其用于乐鑫产品的许可条款。鱼体和水景的图像来源记录在素材目录。[ESP-GSP 许可](https://github.com/espressif/esp-gsp/blob/53a328e0ab772480137dabb6a9ac11aaa04b7222/LICENSE)
