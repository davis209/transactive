using System;
using System.Drawing;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Threading;
using System.Windows.Forms;

namespace TrainVoiceSimulator
{
    public sealed class MainForm : Form
    {
        private readonly TextBox bindIp = new TextBox { Text = "127.0.0.1", Width = 105 };
        private readonly NumericUpDown bindPort = Number(1, 65535, 61001, 65);
        private readonly TextBox ccwIp = new TextBox { Text = "127.0.0.1", Width = 105 };
        private readonly NumericUpDown ccwPort = Number(1, 65535, 61002, 65);
        private readonly NumericUpDown trainId = Number(1, 254, 1, 48);
        private readonly NumericUpDown tccuId = Number(1, 254, 1, 48);
        private readonly NumericUpDown dintId = Number(1, 254, 1, 48);
        private readonly NumericUpDown piId = Number(1, 254, 1, 48);
        private readonly NumericUpDown cameraId = Number(0, 255, 1, 48);
        private readonly CheckBox allTrains = new CheckBox { Text = "应答所有列车 ID", Checked = true, AutoSize = true };
        private readonly CheckBox autoReply = new CheckBox { Text = "自动回复 0x01", Checked = true, AutoSize = true };
        private readonly ComboBox replyResult = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 118 };
        private readonly TextBox calleeInfo = new TextBox { Text = "006015", MaxLength = 6, Width = 85 };
        private readonly CheckBox autoTextAck = new CheckBox { Text = "自动确认 0x25", Checked = true, AutoSize = true };
        private readonly ComboBox audioFunction = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 180 };
        private readonly TextBox rawHex = new TextBox { Dock = DockStyle.Fill, Font = new Font("Consolas", 10) };
        private readonly DataGridView grid = new DataGridView();
        private readonly Label state = new Label { Text = "未监听", AutoSize = true, ForeColor = Color.DarkRed, Padding = new Padding(5, 6, 4, 0) };
        private readonly Button start = new Button { Text = "开始监听", AutoSize = true };
        private readonly Button stop = new Button { Text = "停止", AutoSize = true, Enabled = false };
        private readonly object socketLock = new object();
        private UdpClient socket;
        private Thread receiver;
        private byte sequence;
        private volatile bool running;
        private const int MaxRows = 3000;

        // WinForms on .NET 4.6.1 has no TextBox.PlaceholderText.
        private static NumericUpDown Number(int min, int max, int value, int width) { return new NumericUpDown { Minimum = min, Maximum = max, Value = value, Width = width }; }
        private static Label LabelOf(string text) { return new Label { Text = text, AutoSize = true, Padding = new Padding(3, 7, 0, 0) }; }
        private static Button ButtonOf(string text, EventHandler action) { var b = new Button { Text = text, AutoSize = true, Height = 30 }; b.Click += action; return b; }
        private static FlowLayoutPanel Flow() { return new FlowLayoutPanel { Dock = DockStyle.Fill, WrapContents = true, AutoScroll = true, Padding = new Padding(4) }; }
        private static GroupBox Group(string title, Control content) { var g = new GroupBox { Text = title, Dock = DockStyle.Fill, Padding = new Padding(8) }; g.Controls.Add(content); return g; }

        public MainForm()
        {
            Text = "TrainVoiceAgent 列车 UDP 协议模拟器";
            ClientSize = new Size(1280, 820); MinimumSize = new Size(1040, 720); StartPosition = FormStartPosition.CenterScreen;
            Font = new Font("Microsoft YaHei UI", 9F);
            replyResult.Items.AddRange(new object[] { "1 允许", "0 拒绝", "不回复" }); replyResult.SelectedIndex = 0;
            audioFunction.Items.AddRange(new object[] { "2 CCW 实时广播", "4 预录广播", "6 司机通话", "10 乘客对讲", "11 监听" }); audioFunction.SelectedIndex = 0;
            var layout = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 1, RowCount = 5, Padding = new Padding(8) };
            layout.RowStyles.Add(new RowStyle(SizeType.Absolute, 108)); layout.RowStyles.Add(new RowStyle(SizeType.Absolute, 88));
            layout.RowStyles.Add(new RowStyle(SizeType.Absolute, 128)); layout.RowStyles.Add(new RowStyle(SizeType.Percent, 100)); layout.RowStyles.Add(new RowStyle(SizeType.Absolute, 66));
            Controls.Add(layout);
            var network = Flow();
            network.Controls.AddRange(new Control[] { LabelOf("本机绑定 IP"), bindIp, LabelOf("接收端口"), bindPort, LabelOf("CCW IP"), ccwIp,
                LabelOf("CCW 接收端口"), ccwPort, start, stop, state, LabelOf("列车 ID"), trainId, LabelOf("TCCU ID"), tccuId,
                LabelOf("司机 DINT ID"), dintId, LabelOf("乘客 PI ID"), piId, LabelOf("摄像头 ID"), cameraId, allTrains });
            start.Click += StartListening; stop.Click += StopListening;
            layout.Controls.Add(Group("1  网络与设备配置", network), 0, 0);
            var reply = Flow(); reply.Controls.AddRange(new Control[] { autoReply, LabelOf("回复结果"), replyResult, LabelOf("Callee Info (6 ASCII)"), calleeInfo, autoTextAck,
                LabelOf("自动回复使用请求中的列车、TCCU 和序号，发往上面配置的 CCW 地址。") });
            layout.Controls.Add(Group("2  0x01 音频请求自动回复", reply), 0, 1);
            var events = Flow(); events.Controls.Add(LabelOf("事件发送使用上面的列车和设备 ID："));
            events.Controls.Add(ButtonOf("司机请求 0x06", (s,e) => SendEvent(0x06, 0x01, (byte)dintId.Value, new byte[]{1,0})));
            events.Controls.Add(ButtonOf("司机取消 0x06", (s,e) => SendEvent(0x06, 0x01, (byte)dintId.Value, new byte[]{0,0})));
            events.Controls.Add(ButtonOf("PI 激活 0x03", (s,e) => SendEvent(0x03, 0x03, (byte)piId.Value, new byte[]{1,0,0})));
            events.Controls.Add(ButtonOf("PI 空闲 0x03", (s,e) => SendEvent(0x03, 0x03, (byte)piId.Value, new byte[]{0,0,0})));
            events.Controls.Add(ButtonOf("PI 通话 0x03", (s,e) => SendEvent(0x03, 0x03, (byte)piId.Value, new byte[]{2,0,0})));
            events.Controls.Add(ButtonOf("PI 监听 0x03", (s,e) => SendEvent(0x03, 0x03, (byte)piId.Value, new byte[]{3,0,0})));
            events.Controls.Add(LabelOf("音频功能")); events.Controls.Add(audioFunction);
            events.Controls.Add(ButtonOf("音频中断 Reset 0x02", (s,e) => SendEvent(0x02, 0x02, (byte)tccuId.Value, new byte[]{SelectedFunction(),2,0,0,0,0,0,0,0})));
            events.Controls.Add(ButtonOf("TCCU 心跳 0x08", (s,e) => SendEvent(0x08, 0x02, (byte)tccuId.Value, new byte[]{1,0,0,0,0,0})));
            events.Controls.Add(ButtonOf("MD DI 0x09", (s,e) => SendEvent(0x09, 0x02, (byte)tccuId.Value, new byte[]{1,2,3,0})));
            events.Controls.Add(ButtonOf("MD RS422 0x0D", (s,e) => SendEvent(0x0d, 0x02, (byte)tccuId.Value, new byte[17])));
            events.Controls.Add(ButtonOf("行李检测 0x0C", (s,e) => SendEvent(0x0c, 0x02, (byte)tccuId.Value, new byte[]{(byte)cameraId.Value,1,0})));
            events.Controls.Add(ButtonOf("行李清除 0x0C", (s,e) => SendEvent(0x0c, 0x02, (byte)tccuId.Value, new byte[]{(byte)cameraId.Value,0,0})));
            layout.Controls.Add(Group("3  模拟列车主动事件", events), 0, 2);
            ConfigureGrid();
            var logPanel = new Panel { Dock = DockStyle.Fill }; logPanel.Controls.Add(grid);
            var toolbar = new FlowLayoutPanel { Dock = DockStyle.Top, Height = 34, FlowDirection = FlowDirection.RightToLeft };
            toolbar.Controls.Add(ButtonOf("清空记录", (s,e) => grid.Rows.Clear())); logPanel.Controls.Add(toolbar);
            layout.Controls.Add(Group("4  收发报文日志", logPanel), 0, 3);
            var raw = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 2 }; raw.ColumnStyles.Add(new ColumnStyle(SizeType.Percent,100)); raw.ColumnStyles.Add(new ColumnStyle(SizeType.Absolute,110));
            raw.Controls.Add(rawHex, 0, 0); raw.Controls.Add(ButtonOf("发送原始 HEX", (s,e) => SendRaw()), 1, 0);
            layout.Controls.Add(Group("5  原始 UDP 报文（十六进制字节）", raw), 0, 4);
            FormClosing += (s,e) => StopSocket();
        }

        private void ConfigureGrid()
        {
            grid.Dock = DockStyle.Fill; grid.AllowUserToAddRows = false; grid.AllowUserToDeleteRows = false; grid.ReadOnly = true;
            grid.RowHeadersVisible = false; grid.SelectionMode = DataGridViewSelectionMode.FullRowSelect;
            grid.AutoSizeRowsMode = DataGridViewAutoSizeRowsMode.AllCells; grid.DefaultCellStyle.WrapMode = DataGridViewTriState.True;
            grid.Columns.Add(new DataGridViewTextBoxColumn { Name = "Time", HeaderText = "时间", Width = 90 });
            grid.Columns.Add(new DataGridViewTextBoxColumn { Name = "Direction", HeaderText = "方向", Width = 55 });
            grid.Columns.Add(new DataGridViewTextBoxColumn { Name = "Remote", HeaderText = "对端", Width = 140 });
            grid.Columns.Add(new DataGridViewTextBoxColumn { Name = "Summary", HeaderText = "解析 / 状态", AutoSizeMode = DataGridViewAutoSizeColumnMode.Fill, FillWeight = 48 });
            grid.Columns.Add(new DataGridViewTextBoxColumn { Name = "Hex", HeaderText = "UDP 原始报文（HEX）", AutoSizeMode = DataGridViewAutoSizeColumnMode.Fill, FillWeight = 52, DefaultCellStyle = new DataGridViewCellStyle { Font = new Font("Consolas", 9) } });
        }

        private void StartListening(object sender, EventArgs args)
        {
            IPAddress ip, target;
            if (!IPAddress.TryParse(bindIp.Text.Trim(), out ip) || ip.AddressFamily != AddressFamily.InterNetwork ||
                !IPAddress.TryParse(ccwIp.Text.Trim(), out target) || target.AddressFamily != AddressFamily.InterNetwork)
            { MessageBox.Show(this, "请输入有效的 IPv4 地址。", "配置错误"); return; }
            try
            {
                var client = new UdpClient(new IPEndPoint(ip, (int)bindPort.Value));
                client.Client.ReceiveTimeout = 500;
                lock (socketLock) { socket = client; running = true; }
                receiver = new Thread(() => ReceiveLoop(client)) { IsBackground = true, Name = "TrainSimulatorUdp" }; receiver.Start();
                start.Enabled = false; stop.Enabled = true; bindIp.Enabled = false; bindPort.Enabled = false;
                state.Text = "监听中"; state.ForeColor = Color.DarkGreen;
                Log("状态", "", "UDP 已绑定 " + ip + ":" + bindPort.Value, "");
            }
            catch (Exception ex) { MessageBox.Show(this, ex.Message, "无法监听"); }
        }

        private void StopListening(object sender, EventArgs args) { StopSocket(); }
        private void StopSocket()
        {
            running = false;
            lock (socketLock) { if (socket != null) { socket.Close(); socket = null; } }
            if (receiver != null && receiver.IsAlive) receiver.Join(1500); receiver = null;
            start.Enabled = true; stop.Enabled = false; bindIp.Enabled = true; bindPort.Enabled = true;
            state.Text = "未监听"; state.ForeColor = Color.DarkRed;
        }
        private void ReceiveLoop(UdpClient client)
        {
            while (running)
            {
                try
                {
                    IPEndPoint remote = new IPEndPoint(IPAddress.Any, 0);
                    byte[] bytes = client.Receive(ref remote);
                    if (IsDisposed || !IsHandleCreated) continue;
                    BeginInvoke((Action)(() => HandleReceived(client, bytes, remote)));
                }
                catch (SocketException ex) { if (ex.SocketErrorCode != SocketError.TimedOut && running) SafeLog("接收错误: " + ex.Message); }
                catch (ObjectDisposedException) { break; }
                catch (InvalidOperationException) { break; }
                catch (Exception ex) { if (running) SafeLog("接收错误: " + ex.Message); }
            }
        }
        private void HandleReceived(UdpClient client, byte[] bytes, IPEndPoint remote)
        {
            TrainFrame frame;
            try { frame = TrainProtocol.Decode(bytes); Log("接收", remote.ToString(), TrainProtocol.Describe(frame), TrainProtocol.Hex(bytes)); }
            catch (Exception ex) { Log("接收", remote.ToString(), "无效报文: " + ex.Message, TrainProtocol.Hex(bytes)); return; }
            if (running && ReferenceEquals(client, socket) && autoTextAck.Checked && frame.Type == 0x25 &&
                frame.SourceTrain == 0 && frame.DestinationType == 0xff && frame.DestinationIndex == 0xff)
            {
                var ack = new TrainFrame { SourceTrain = frame.DestinationTrain, DestinationTrain = 0,
                    SourceType = 2, SourceIndex = (byte)tccuId.Value, DestinationType = frame.SourceType,
                    DestinationIndex = frame.SourceIndex, Type = 0x26, Sequence = frame.Sequence, Data = new byte[] { 1, 0 } };
                SendFrame(ack); return;
            }
            if (!running || !ReferenceEquals(client, socket) || !autoReply.Checked || replyResult.SelectedIndex == 2 ||
                frame.Type != 0x01 || frame.Data.Length != 4 || frame.SourceTrain != 0 || frame.SourceType != 0x80 || frame.SourceIndex != 1 ||
                frame.DestinationType != 2 || frame.DestinationIndex != (byte)tccuId.Value || frame.DestinationTrain == 0 || frame.DestinationTrain == 255 ||
                (!allTrains.Checked && frame.DestinationTrain != (byte)trainId.Value)) return;
            byte answer = replyResult.SelectedIndex == 0 ? (byte)1 : (byte)0;
            if (frame.Data[1] == 0) answer = 1; // The ICD specifies stop requests are always approved.
            string info = calleeInfo.Text;
            if (info.Length != 6 || System.Linq.Enumerable.Any(info, c => c < 0x20 || c > 0x7e))
            { Log("错误", "", "Callee Info 必须是 6 个可打印 ASCII 字符。", ""); return; }
            byte[] replyData = new byte[9]; replyData[0] = frame.Data[0]; replyData[1] = answer;
            Encoding.ASCII.GetBytes(info).CopyTo(replyData, 2);
            var response = new TrainFrame { SourceTrain = frame.DestinationTrain, DestinationTrain = 0,
                SourceType = frame.DestinationType, SourceIndex = frame.DestinationIndex, DestinationType = frame.SourceType,
                DestinationIndex = frame.SourceIndex, Type = 2, Sequence = frame.Sequence,
                Data = replyData };
            SendFrame(response);
        }
        private byte SelectedFunction() { byte[] values = { 2, 4, 6, 10, 11 }; return values[audioFunction.SelectedIndex]; }
        private void SendEvent(byte type, byte deviceType, byte deviceIndex, byte[] data)
        {
            var frame = new TrainFrame { SourceTrain = (byte)trainId.Value, DestinationTrain = 0, SourceType = deviceType, SourceIndex = deviceIndex,
                DestinationType = 0x80, DestinationIndex = 1, Type = type, Sequence = sequence++, Data = data };
            SendFrame(frame);
        }
        private void SendFrame(TrainFrame frame) { SendBytes(TrainProtocol.Encode(frame), TrainProtocol.Describe(frame)); }
        private void SendRaw()
        {
            try { byte[] bytes = TrainProtocol.ParseHex(rawHex.Text); string details;
                try { details = TrainProtocol.Describe(TrainProtocol.Decode(bytes)); } catch (Exception ex) { details = "自定义报文（无效帧: " + ex.Message + "）"; }
                SendBytes(bytes, details);
            } catch (Exception ex) { MessageBox.Show(this, ex.Message, "报文错误"); }
        }
        private void SendBytes(byte[] bytes, string description)
        {
            IPAddress ip;
            if (!IPAddress.TryParse(ccwIp.Text.Trim(), out ip) || ip.AddressFamily != AddressFamily.InterNetwork)
            { MessageBox.Show(this, "CCW IP 必须是有效的 IPv4 地址。", "配置错误"); return; }
            var target = new IPEndPoint(ip, (int)ccwPort.Value);
            try
            {
                lock (socketLock) { if (socket == null) throw new InvalidOperationException("请先开始监听。"); socket.Send(bytes, bytes.Length, target); }
                Log("发送", target.ToString(), description, TrainProtocol.Hex(bytes));
            }
            catch (Exception ex) { Log("错误", target.ToString(), "发送失败: " + ex.Message, TrainProtocol.Hex(bytes)); }
        }
        private void SafeLog(string message) { try { if (!IsDisposed && IsHandleCreated) BeginInvoke((Action)(() => Log("错误", "", message, ""))); } catch (InvalidOperationException) {} }
        private void Log(string direction, string remote, string summary, string hex)
        {
            if (grid.Rows.Count >= MaxRows) grid.Rows.RemoveAt(0);
            int row = grid.Rows.Add(DateTime.Now.ToString("HH:mm:ss.fff"), direction, remote, summary, hex);
            if (direction == "错误" || summary.StartsWith("无效报文")) grid.Rows[row].DefaultCellStyle.ForeColor = Color.Firebrick;
            else if (direction == "发送") grid.Rows[row].DefaultCellStyle.ForeColor = Color.RoyalBlue;
            if (grid.Rows.Count > 0) grid.FirstDisplayedScrollingRowIndex = grid.Rows.Count - 1;
        }
    }
}
