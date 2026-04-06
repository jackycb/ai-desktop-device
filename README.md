# AI 桌面设备 - XIAO ESP32-S3 Sense

基于 Seeed Studio XIAO ESP32-S3 Sense 的 AI 桌面伴侣。按键唤醒后进入持续对话模式，通过摄像头+麦克风感知环境，结合阿里云 AI 进行情绪识别、多模态对话和语音播报。2 分钟无语音自动休眠，再次按键唤醒。

## 系统架构

```
┌──────────────────────────────────────────────┐
│            XIAO ESP32-S3 Sense                │
│                                              │
│  ┌─────────┐  ┌──────────┐  ┌────────────┐  │
│  │ OV2640   │  │ PDM Mic  │  │ MAX98357A  │  │
│  │ 摄像头   │  │ 麦克风   │  │ I2S 功放   │  │
│  └────┬─────┘  └────┬─────┘  └─────▲──────┘  │
│       │             │              │          │
│  ┌────▼─────────────▼──────────────┴───────┐  │
│  │            对话状态机                    │  │
│  │  按键唤醒 → emotion_detect (拍照+录音)  │  │
│  │  → followup (仅录音) → chat (拍照+录音) │  │
│  │  → 2分钟无声 → 休眠                     │  │
│  └─────────────────┬───────────────────────┘  │
└────────────────────┼──────────────────────────┘
                     │ WiFi / HTTP(S)
                     ▼
┌──────────────────────────────────────────────┐
│          阿里云服务器 (Flask)                  │
│                                              │
│  emotion_detect:  Paraformer(ASR)            │
│                   + Qwen-VL(情绪识别)        │
│                   + CosyVoice(TTS) → PCM     │
│                                              │
│  followup:        Paraformer(ASR)            │
│                   + Qwen-Plus(情感追问)       │
│                   + CosyVoice(TTS) → PCM     │
│                                              │
│  chat:            Paraformer(ASR)            │
│                   + Qwen-VL/Plus(多模态对话)  │
│                   + CosyVoice(TTS) → PCM     │
└──────────────────────────────────────────────┘
```

## 硬件清单

| 组件 | 型号 | 说明 |
|------|------|------|
| 主控 | XIAO ESP32-S3 Sense | 含摄像头+麦克风 |
| 功放 | MAX98357A I2S 模块 | 3W D类功放 |
| 喇叭 | 8Ω 2W 小喇叭 | 配合功放使用 |
| 按键 | 轻触按键 | 触发交互 |
| 电源 | USB-C 或 3.7V 锂电池 | |

## 硬件接线

### MAX98357A I2S 功放接线

| MAX98357A | XIAO ESP32-S3 | 说明 |
|-----------|---------------|------|
| VIN       | 3V3           | 电源 |
| GND       | GND           | 地线 |
| BCLK      | D0 (GPIO1)    | 位时钟 |
| LRC       | D4 (GPIO5)    | 左右声道时钟 |
| DIN       | D2 (GPIO3)    | 数据输入 |

### 按键接线

| 按键 | XIAO ESP32-S3 | 说明 |
|------|---------------|------|
| 一端 | D1 (GPIO2)    | 信号线（内部上拉） |
| 另一端 | GND          | 接地 |

### 接线示意图

```
                    XIAO ESP32-S3 Sense
                   ┌─────────────────┐
                   │  ┌───────────┐  │
                   │  │  OV2640   │  │  ← 板载摄像头
                   │  │  Camera   │  │
                   │  └───────────┘  │
                   │  ┌───────────┐  │
                   │  │   PDM     │  │  ← 板载麦克风
                   │  │   Mic     │  │
                   │  └───────────┘  │
         ┌─────────┤D0            D10├
  BCLK───┤         │              D9 ├
         │ ┌───BTN─┤D1            D8 ├
         │ │  DIN───┤D2            D7 ├
         │ │       ─┤D3            D6 ├
         │ │  LRC───┤D4            D5 ├
         │ │   3V3──┤3V3          GND├──┐
         │ │   GND──┤GND          5V ├  │
         │ │        └─────────────────┘  │
         │ │                             │
    ┌────┴─┴──────┐    ┌─────┐          │
    │ MAX98357A   │    │ BTN │          │
    │   VIN─3V3   │    │     ├──────GND─┘
    │   GND─GND   │    └─────┘
    │   SPK+──┐   │
    │   SPK-──┤   │
    └─────────┘   │
              ┌───┴───┐
              │ 喇叭   │
              │ 8Ω 2W  │
              └───────┘
```

## 快速开始

### 1. 服务端部署（阿里云 ECS）

```bash
# 安装依赖
cd server
pip install -r requirements.txt

# 配置环境变量
cp .env.example .env
# 编辑 .env，填入你的 DashScope API Key 和设备鉴权 Token
# 在阿里云 DashScope 控制台获取 API Key: https://dashscope.console.aliyun.com/

# 启动服务（默认监听 0.0.0.0:5000，明文 HTTP）
python app.py
# 或使用启动脚本（支持 FLASK_HOST / FLASK_PORT 环境变量）
bash start.sh
```

> **注意：** `python app.py` 和 `start.sh` 都会自动加载 `server/.env` 文件（通过 `python-dotenv`）。`DASHSCOPE_API_KEY` 未配置时服务会拒绝启动。

> **生产环境 HTTPS：** Flask 本身只提供 HTTP。如需 HTTPS，请在 Flask 前部署反向代理（Caddy / nginx）终止 TLS，Flask 监听 127.0.0.1 内部端口。示例：
> ```
> # Caddy 示例（自动签发证书）
> :5000 {
>     reverse_proxy 127.0.0.1:5002
> }
> # 此时 Flask 启动参数改为：FLASK_HOST=127.0.0.1 FLASK_PORT=5002 bash start.sh
> # 固件配置：SERVER_PORT=5000, SERVER_USE_TLS=1
> ```

**环境变量说明：**

| 变量 | 必填 | 默认值 | 说明 |
|------|------|--------|------|
| `DASHSCOPE_API_KEY` | 是 | — | 阿里云 DashScope API Key |
| `DEVICE_TOKEN` | 否 | 空 | 设备鉴权 Token，留空则跳过鉴权（开发模式） |
| `MAX_REQUEST_SIZE` | 否 | 8388608 | 请求体总大小上限（字节），默认 8MB |
| `QWEN_VL_MODEL` | 否 | qwen-vl-max | 多模态视觉模型 |
| `QWEN_TEXT_MODEL` | 否 | qwen-plus | 纯文本对话模型 |
| `ASR_MODEL` | 否 | paraformer-realtime-v2 | 语音识别模型 |
| `TTS_MODEL` | 否 | cosyvoice-v1 | 语音合成模型 |
| `TTS_VOICE` | 否 | longxiaochun | TTS 音色 |
| `TTS_SAMPLE_RATE` | 否 | 16000 | TTS 采样率 |
| `FLASK_HOST` | 否 | 0.0.0.0 | Flask 监听地址（start.sh 使用） |
| `FLASK_PORT` | 否 | 5000 | Flask 监听端口（start.sh 使用） |

### 2. 固件烧录

1. 安装 [PlatformIO](https://platformio.org/)
2. 创建本地配置文件:
   ```bash
   cd firmware/include
   cp config.example.h config_local.h
   # 编辑 config_local.h，设置 WiFi、服务器地址和鉴权 Token
   ```
3. 配置连接协议（在 `config_local.h` 中）:

   | 场景 | `SERVER_USE_TLS` | `ALLOW_INSECURE_TLS` | `SERVER_CA_CERT` | 说明 |
   |------|------------------|----------------------|------------------|------|
   | 开发（直连 Flask） | 0（默认） | 不需要 | 不需要 | 明文 HTTP，最简单 |
   | 生产（反代 TLS + CA 证书） | 1 | 0（默认） | PEM 字符串 | 推荐：完整证书校验 |
   | 生产（反代自签名证书） | 1 | 1 | 不需要 | 仅开发/调试，跳过证书验证 |

   > **警告：** `ALLOW_INSECURE_TLS=1` 会禁用证书校验，等同于不加密。仅在无法获取 CA 证书时临时使用。

4. 编译烧录:

```bash
cd firmware
pio run -t upload
pio device monitor  # 查看串口日志
```

> **注意：** `config_local.h` 已被 `.gitignore` 排除，不会被提交到版本库。

### 3. 接口鉴权

设备请求服务端时需携带鉴权头（`DEVICE_TOKEN` 为空时跳过校验）：

```
Authorization: Bearer <your-device-token>
```

或:

```
X-Device-Token: <your-device-token>
```

鉴权失败返回 `401 Unauthorized`。`/health` 端点不需要鉴权。

所有响应（包括 401/413 等错误）都会在响应头中返回 `X-Request-Id`，可用于日志追踪。

**请求体大小限制：** 服务端通过 `MAX_CONTENT_LENGTH` 限制总请求体大小（默认 8MB）。超过限制返回 `413 Request Entity Too Large`。如果前端使用 nginx 反代，还需在 nginx 配置中设置 `client_max_body_size` 为相同或更大的值。

### 4. 使用方法

1. 上电，等待串口显示 `[READY] System ready`
2. 如果初始化失败，LED 会闪烁表示错误状态，串口会输出具体失败原因
3. **按键唤醒** → LED 亮起，进入对话模式
4. **第 1 轮（情绪识别）**：自动拍照 + VAD 录音 → 以 `emotion_detect` 模式上传 → AI 识别情绪并语音回复
5. **第 2 轮（可选追问）**：如果检测到 sad/happy 情绪，下一轮自动使用 `followup` 模式进行情感追问
6. **后续轮次（持续对话）**：每轮 VAD 检测语音 → 拍照 + 录音 → 以 `chat` 模式上传（支持图片+语音多模态）→ 语音播报回复
7. **自动休眠**：连续 2 分钟无语音 → LED 熄灭，进入休眠，等待按键再次唤醒

### 5. 服务端 API 模式

| 模式 | 参数 | 输入 | 说明 |
|------|------|------|------|
| `emotion_detect` | `mode=emotion_detect` | 图片（必需）+ 音频（可选） | 分析用户情绪，返回 `X-Emotion` 和 `X-Need-Followup` 头 |
| `followup` | `mode=followup&emotion=<emotion>` | 音频（必需） | 根据情绪生成追问回复（sad→笑话，happy→正向反馈） |
| `chat` | `mode=chat` | 音频（可选）+ 图片（可选） | 持续多模态对话，有图用 VLM，无图用纯文本模型 |

## 阿里云 DashScope 开通指南

1. 访问 [DashScope控制台](https://dashscope.console.aliyun.com/)
2. 开通以下模型服务：
   - **通义千问VL** (qwen-vl-max) — 多模态视觉理解
   - **Paraformer** (paraformer-v2) — 语音识别
   - **CosyVoice** (cosyvoice-v1) — 语音合成
3. 创建 API Key 并配置到服务端环境变量

## 注意事项

- ESP32-S3 的 PSRAM 必须配置为 **OPI 模式**（platformio.ini 已配置）
- 确保阿里云 ECS 安全组开放 5000 端口（HTTP 或 HTTPS 取决于部署方式）
- 固件默认使用 **HTTP**（`SERVER_USE_TLS=0`），直连 Flask 5000 端口；如需 HTTPS，见上方固件配置表
- 录音最长 30 秒（按键提前停止），可在 `config.example.h` 中修改 `RECORD_MAX_SEC`
- 如需更好音质，可将 `FRAMESIZE_VGA` 改为 `FRAMESIZE_SVGA`
- MAX98357A 的 GAIN 引脚悬空默认 9dB 增益，接 GND 为 3dB（更安静）

## 项目结构

```
ai-desktop-device/
├── firmware/                     # ESP32-S3 固件
│   ├── platformio.ini            # PlatformIO 配置
│   ├── include/
│   │   ├── config.h              # 配置入口（自动选择 local 或 example）
│   │   ├── config.example.h      # 配置模板（含占位符）
│   │   └── config_local.h        # 本地配置（不提交，需自行创建）
│   └── src/
│       └── main.cpp              # 主程序
├── server/                       # 阿里云服务端
│   ├── app.py                    # Flask 路由 & 请求处理
│   ├── config.py                 # 配置（从环境变量读取）
│   ├── auth.py                   # 鉴权中间件
│   ├── services.py               # ASR / VLM / TTS 服务
│   ├── .env.example              # 环境变量模板
│   ├── start.sh                  # 启动脚本
│   ├── test_tts.py               # TTS 测试工具
│   └── requirements.txt          # Python 依赖
├── .gitignore                    # Git 忽略规则
└── README.md                     # 本文件
```
