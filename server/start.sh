#!/bin/bash
# AI 桌面设备 - 服务端启动脚本
# Flask 默认监听 0.0.0.0:5000 (HTTP)。
# 生产环境建议通过反向代理（如 Caddy / nginx）终止 TLS，
# Flask 监听 127.0.0.1 + 内部端口，由反向代理转发。

pkill -f 'python.*app.py' 2>/dev/null
sleep 1

# 从 .env 文件加载环境变量（如果存在）
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ENV_FILE="$SCRIPT_DIR/.env"

if [ -f "$ENV_FILE" ]; then
    echo "从 $ENV_FILE 加载配置..."
    set -a
    source "$ENV_FILE"
    set +a
else
    echo "未找到 .env 文件 ($ENV_FILE)"
    echo "请复制 .env.example 为 .env 并填写配置，或通过环境变量设置。"
fi

# 检查必需的环境变量
if [ -z "$DASHSCOPE_API_KEY" ] || [ "$DASHSCOPE_API_KEY" = "your-dashscope-api-key-here" ]; then
    echo "错误: 请设置 DASHSCOPE_API_KEY 环境变量"
    exit 1
fi

FLASK_HOST="${FLASK_HOST:-0.0.0.0}"
FLASK_PORT="${FLASK_PORT:-5000}"

cd "$SCRIPT_DIR"
echo "启动 Flask: http://${FLASK_HOST}:${FLASK_PORT}"
nohup python3 -c "
import sys; sys.path.insert(0, '.')
from app import app
app.run(host='${FLASK_HOST}', port=${FLASK_PORT}, debug=False)
" > server.log 2>&1 &

sleep 3
tail -20 server.log
echo ""
echo "健康检查:"
curl -s "http://127.0.0.1:${FLASK_PORT}/health"
echo ""
