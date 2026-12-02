# 上位机网关（串口 → HTTP）

开发板通过 **USART1 / 板载 USB 串口桥** 上报文本业务消息，本程序把串口数据变成手机可访问的网页。
开发板本身不联网，电脑承担“串口到网络”的网关角色。

```
STM32F407 ──USART1 115200 8N1──> USB ──COMx──> gateway.py ──HTTP 8765──> 手机/电脑浏览器
```

## 1. 启动参数

| 场景 | 命令 | 说明 |
|---|---|---|
| 真实开发板 | `py gateway.py --port COM5` | 端口号用 `--list` 查 |
| 列出串口 | `py gateway.py --list` | 需要 pyserial |
| 无硬件自测 | `py gateway.py --simulate` | 内置模拟设备，按真实协议输出 |
| 模拟 + 注入传感器错误 | `py gateway.py --simulate --sim-fail-every 3` | 演示 ERR 与“保留旧值” |
| 模拟 + 设备停止上报 | `py gateway.py --simulate --sim-stop-after 3` | 演示 7 s 过期 |
| 换端口 | `--http-port 8766` | 同时跑两个实例时用 |
| 自动开浏览器 | `--open` | 仅本机调试方便 |

完整参数：`py gateway.py --help`

典型完整启动命令（报告里记录的“启动参数”）：

```text
py gateway.py --port COM5 --http-port 8765
py gateway.py --simulate --http-port 8765 --sim-fail-every 0
```

## 2. 依赖

- Python 3.9 或更新版本
- `pyserial`（只有接真实串口时需要）：`py -m pip install -r requirements.txt`
- 模拟模式不依赖任何第三方库

## 3. HTTP 接口

| 方法 | 路径 | 说明 |
|---|---|---|
| GET | `/` | 深色科技风网页（大字温湿度 + 趋势 + 校时） |
| GET | `/api/state` | 缓存的最新样本、链路状态、统计、校时结果 |
| GET | `/api/history` | 最近 ≤180 个有效样本（内存，重启不保留） |
| POST | `/api/time` | 先用 0xFF 探测再发 7 字节；**202 = 已排队**，不等于校时成功 |
| GET | `/api/health` | 健康检查 |

`/api/state` 关键字段：

```json
{
  "link": {"state": "up|silent|closed", "port": "COM5", "age_s": 0.8, "stats": {...}},
  "sample": {"seq": 156, "dev_time": "2026-12-01 14:52:46", "recv_time": "2026-12-01 14:52:46",
             "temp_c": 25.6, "humi_rh": 45.4, "age_s": 1.7, "fresh": true, "expired": false},
  "sensor": {"ok": true, "code": 0, "text": "正常"},
  "sync": {"state": "idle|sent|ok|rejected|failed", "pc_time": "...", "device_time": "...", "code": null}
}
```

## 4. 缓存与过期策略

- 串口只打开一次；网页每秒 `GET /api/state`，读的是**内存缓存**，不会因为刷新页面而重新打开串口。
- 只有 `ST=0` 的 ENV 才更新“最新有效样本”和时间戳；`ST=1` 时保留上次有效值并把状态标为传感器错误。
- 超过 **7 s** 没有新的有效样本 → `expired=true`，网页整页标红为“数据过期”。
- 串口断开 → `link.state="closed"`，网页显示“设备断开”，网关按 1 s→5 s 退避自动重连同一端口。
- 历史最多 **180** 条，掉电/重启即丢（基础版不做持久化）。

## 5. 校时流程（与要求对齐）

1. 点击网页按钮 → `POST /api/time`。
2. 网关用**电脑本地时间**组包，先写 `0xFF` 探测/复位组包边界，再写 7 字节。
3. 立即返回 **HTTP 202**：只表示“已发送/已排队”。
4. 设备整包校验：合法则 `TIME,OK,...` 并更新时钟；非法则 `TIME,ERR,<code>`，时间不变。
5. 网页在 1 s 内轮询到 `sync.state=ok` 才显示“设备已确认校时”，否则显示拒绝原因或错误码。

## 6. 与串口助手的分工

串口助手只用于阶段检查（T2：看 ENV 文本）。运行本网关前请**关闭串口助手**，否则端口被占用。

## 7. 自测

```powershell
py -m unittest discover -s tests -v
```

19 项测试覆盖：ENV/ERR/ACK/TIME/BOOT 解析、越界字段、闰年、7 字节打包（含手册示例
`1A 0B 1C 06 09 29 21`）、180 条上限、7 s 过期、传感器错误保留旧值、校时确认/拒绝。

## 8. 端口约定（报告需解释）

| 端口 | 归属 | 用途 |
|---|---|---|
| 8765 | 电脑（本网关） | HTTP 网页与 API，手机访问 `http://电脑IP:8765/` |
| 9000 | ESP8266（修订版） | ESP 作为 TCP server 的透传端口，设备侧入网时用；基础版不用 |
| 8766 | 电脑 | 第二个网关实例/多设备调试端口（本次用 `--http-port 8766` 作对照演示） |
