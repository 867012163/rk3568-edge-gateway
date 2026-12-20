# RK3568 嵌入式 Linux Modbus 边缘网关

基于 RK3568（Ubuntu 24.04）的 Modbus RTU 采集网关：轮询多个 Modbus 从站的保持寄存器，通过 TCP 将采集结果以文本行广播给多个客户端。

## 功能

- Modbus RTU 主站（Master），读取保持寄存器功能码 `0x03`
- CRC16（Modbus 多项式 `0xA001`，初值 `0xFFFF`）组帧与响应解帧
- 支持多个从站轮询，参数通过配置文件提供
- 响应超时重试（300ms × 3 次），单个从站失败不影响其他从站
- 串口 raw 模式（termios，8N1，115200）
- 串口打开失败/断开后自动重试并重新打开设备
- 区分 Modbus 超时与串口 I/O 错误（`MB_ERR_TIMEOUT` / `MB_ERR_IO`）
- 独立采集线程 + 互斥锁保护的共享快照
- `epoll` 多客户端 TCP 服务（最多 16 个客户端）
- 客户端 socket 非阻塞，每客户端输出缓冲，`EPOLLOUT` 驱动发送
- 配置文件加载 + 命令行参数覆盖
- systemd 开机自启，进程异常退出后自动重启
- `SIGINT` / `SIGTERM` 优雅退出，`SIGPIPE` 忽略
- 带时间戳日志输出到 stderr
- 支持 x86 本地构建与 aarch64 静态交叉编译

## 架构

```
Modbus 从站 (Modbus Slave / 实际设备)
        │ RTU over serial (socat 虚拟串口 / /dev/ttyUSB0)
        ▼
  poll_thread
  ─ modbus_master_read(): 发请求、等响应、校验 CRC、解析寄存器
  ─ 写入 g_data[]（pthread_mutex 保护）
        │
        ▼
  main thread (epoll)
  ─ listen socket: accept 新客户端，放入 g_clients[]
  ─ 客户端可读: 读/丢弃数据；read 返回 0 时关闭连接
  ─ 客户端可写 (EPOLLOUT): client_flush() 发送输出缓冲
  ─ format_snapshot() 生成文本快照 → client_queue() 追加到每个客户端
        │ TCP (默认 8888)
        ▼
  多个 TCP 客户端
```

### 线程模型

| 线程 | 职责 |
|---|---|
| 主线程 | `epoll` 管理监听 socket 和所有客户端连接，负责广播 |
| 采集线程 | 循环轮询配置中的从站，更新 `g_data` |

`g_data` 由 `g_data_mtx` 互斥锁保护；采集线程写、主线程读快照。

## 目录结构

```
gateway/
├── src/
│   ├── main.c          参数解析、采集线程、epoll 主循环、客户端管理
│   ├── serial.c        串口打开与 termios 配置
│   ├── net.c           TCP 监听 socket
│   ├── log.c           带时间戳日志
│   ├── modbus.c        CRC16、组帧、解帧
│   ├── modbus_master.c Modbus 主站超时/重试/收发封装
│   └── config.c        配置文件解析
├── include/            对应头文件
├── tests/
│   └── modbus_poll.c   多从站轮询测试程序（不含 TCP 服务）
├── gateway.conf        配置文件示例
├── makefile
└── README.md
```

## 编译

```bash
make                 # 本机 x86 版本 → ./gateway
make gateway_arm     # aarch64 静态版本 → ./gateway_arm
make clean
```

交叉编译需要 `aarch64-linux-gnu-gcc`。`gateway_arm` 为静态链接，可直接拷贝到板子上运行。

## 运行

```bash
./gateway -c gateway.conf
```

命令行参数：

```
-s 串口设备（覆盖配置）
-p TCP 监听端口（覆盖配置）
-c 配置文件路径
-h 显示帮助
```

例如：

```bash
./gateway -c gateway.conf -p 9000 -s /dev/ttyUSB0
```

## 配置文件

默认示例 `gateway.conf`：

```
# 串口设备
serial_dev = /tmp/ttyA

# TCP 监听端口
tcp_port = 8888

# 轮询周期(ms)
poll_interval_ms = 1000

# 从站: 地址,起始寄存器,数量
slave = 1,0,10
slave = 2,0,10
```

- `serial_dev`：串口设备路径
- `tcp_port`：TCP 监听端口
- `poll_interval_ms`：每轮从站轮询后的间隔
- `slave`：可重复多行，格式 `从站地址,起始寄存器,数量`

## 数据输出格式

每个 TCP 客户端收到文本行快照：

```
slave=1 reg=0 val=100
slave=1 reg=1 val=200
...
slave=2 reg=0 val=300
```

每次采集轮询更新后，主线程会把最新快照广播给所有已连接客户端。

## 测试方法（无硬件）

### 1. Windows 启动 Modbus Slave

打开 Modbus Slave → Connection → Connect：

- Connection Type：`Modbus RTU Over TCP/IP`
- 勾选 `Any Address`
- Port：`1503`
- 点 OK

配置两个从站窗口：

- Slave ID = 1，Function = `03 Holding Register (4x)`，Address = 0，Quantity = 10
- Slave ID = 2，Function = `03 Holding Register (4x)`，Address = 0，Quantity = 10

给两个窗口的寄存器 0–9 填上测试值（例如从站 1 填 100、200…，从站 2 填 300、400…）。

### 2. WSL 用 socat 连接 Modbus Slave

```bash
socat -d -d PTY,raw,echo=0,link=/tmp/ttyA \
  TCP4:$(ip route | awk '/default/{print $3}'):1503
```

确认连接：

```bash
ss -tn | grep 1503      # 应看到 ESTAB
ls -l /tmp/ttyA
```

### 3. 启动网关

```bash
./gateway -c gateway.conf
```

### 4. 用 Python 客户端测试

```bash
python3 - <<'PY'
import socket
s = socket.create_connection(("127.0.0.1", 8888))
while True:
    data = s.recv(4096)
    if not data:
        break
    print(data.decode(), end="")
PY
```

多开几个终端跑同样脚本，可验证多客户端广播。

## RK3568 板端运行

在 WSL 交叉编译后拷贝到板子：

```bash
make gateway_arm
file gateway_arm          # ELF 64-bit ... ARM aarch64
scp gateway_arm gateway.conf board:~/
```

板子上安装 socat（需联网）：

```bash
sudo apt update
sudo apt install -y socat
```

如果 Modbus Slave 在 Windows 上（例如 Windows 热点地址 `192.168.137.1`）：

```bash
socat -d -d PTY,raw,echo=0,link=/tmp/ttyA TCP4:192.168.137.1:1503
```

另开终端：

```bash
chmod +x gateway_arm
./gateway_arm -c gateway.conf
```

从 PC 连接板子 IP:8888（板子 IP 用 `hostname -I` 查询）：

```python
python3 -c "import socket; s=socket.create_connection(('192.168.137.74',8888)); print(s.recv(4096).decode())"
```

## systemd 开机自启

把程序和配置放到固定位置：

```bash
sudo mkdir -p /opt/gateway
sudo cp ~/gateway_arm /opt/gateway/gateway
sudo cp ~/gateway.conf /opt/gateway/gateway.conf
sudo chmod +x /opt/gateway/gateway
sudo chown -R kickpi:kickpi /opt/gateway
```

创建 `/etc/systemd/system/gateway.service`：

```bash
sudo tee /etc/systemd/system/gateway.service >/dev/null <<'EOF'
[Unit]
Description=RK3568 Modbus Edge Gateway
After=network-online.target
Wants=network-online.target

[Service]
Type=simple
User=kickpi
Group=kickpi
WorkingDirectory=/opt/gateway
ExecStart=/opt/gateway/gateway -c /opt/gateway/gateway.conf
Restart=always
RestartSec=3

[Install]
WantedBy=multi-user.target
EOF
```

启用服务：

```bash
sudo systemctl daemon-reload
sudo systemctl enable --now gateway
systemctl status gateway
sudo journalctl -u gateway -f
```

更新程序：

```bash
# WSL
make gateway_arm
scp gateway_arm board:/tmp/gateway_arm

# 板子
sudo cp /tmp/gateway_arm /opt/gateway/gateway
sudo systemctl restart gateway
```

> 注意：当前示例配置使用 `serial_dev = /tmp/ttyA`（由 socat 创建），
> gateway.service 需与 socat 使用同一个用户（这里统一为 `kickpi`）；
> 若使用真实串口，改为 `/dev/ttyUSB0` 并确保 `kickpi` 在 `dialout` 组。

## 串口断线重连

- 采集线程负责 `serial_open`/`close`；打开失败时每秒重试，不退出主进程
- 串口读取返回 0/错误或 `select` 返回 I/O 错误时，关闭 fd 并在下一轮重新打开
- 单台从站超时（`MB_ERR_TIMEOUT`）只标记该从站本轮失败，不触发串口重开
- TCP 客户端连接保持，串口恢复后下一轮采集会自动继续广播数据

## 已知限制

- 仅支持 Modbus 功能码 `0x03`（读保持寄存器），不支持 `0x01/0x02/0x04/0x06/0x10` 等
- 串口参数固定为 115200 8N1 raw 模式，暂未配置化
- `modbus_master_read` 是阻塞式，采集线程一次只轮询一个从站；慢从站会延迟后续从站
- 串口重连重试间隔固定为 1 秒；若使用 socat 虚拟串口，socat 进程本身仍需单独托管
- 没有数据持久化/断网缓存，也没有 MQTT/HTTP 上报
- 输出格式为简单文本行，未做长度前缀/协议分帧
- 客户端输出缓冲固定 4096 字节，缓冲满时当前实现会丢弃本次快照并打日志
- 广播触发由主循环驱动，数据未变化时也会重复发送
- 配置值未做完整范围校验（地址 1–247、count 1–125、端口范围等）
- 没有认证/TLS/访问控制；仅适合局域网内学习与联调

## 后续计划

1. 从站离线状态上报、配置校验与更完整的错误日志
2. 数据变化触发发送 + 定时心跳/状态上报
3. SQLite 本地缓存、断网补传
4. MQTT 上报、HTTP 状态页
5. LVGL 本地 HMI 进程（Unix socket 与采集进程通信）
6. 日志轮转与长期运行监控
7. 补充单元测试（CRC/组帧/解帧/配置解析）和 CI

## 已实现的关键技术点

- `termios`：`cfmakeraw`、8N1、`CLOCAL | CREAD`、`tcsetattr`
- `select`/超时读：`read_exact` 返回 `MB_ERR_TIMEOUT`/`MB_ERR_IO`，对串口响应设置 300ms 超时，处理 `EINTR`
- `write_all`：循环处理短写，`EINTR` 重试
- `epoll`：`epoll_create1`、`EPOLLIN`/`EPOLLOUT`、`EPOLLERR`/`EPOLLHUP`、`epoll_ctl`
- 非阻塞 socket：`fcntl(O_NONBLOCK)` + `EAGAIN` 处理 + 每客户端发送缓冲
- 线程同步：`pthread_mutex` 保护共享快照；主线程退出前 `pthread_join` 等待采集线程
- 信号处理：`SIGINT`/`SIGTERM` 置位 `sig_atomic_t g_stop`，`SIGPIPE` 忽略
- 串口重连：采集线程管理 fd 生命周期，I/O 错误时关闭并每秒重试打开
- systemd：`Restart=always`、以 `kickpi` 用户运行、开机自启
- Modbus RTU：大端寄存器、CRC 低字节在前、异常响应（功能码最高位置 1）

## 已在 RK3568 上验证

- 交叉编译产物在 RK3568（Ubuntu 24.04，内核 6.1）上运行
- 通过 Modbus Slave（RTU over TCP / socat 虚拟串口）读取两个从站各 10 个保持寄存器
- TCP 客户端能收到 `slave=1/2 reg=... val=...` 快照
- 串口断开后网关持续运行并每秒重试，socat 恢复后自动继续采集
- systemd 服务以 `kickpi` 用户运行，支持开机自启和异常自动重启
