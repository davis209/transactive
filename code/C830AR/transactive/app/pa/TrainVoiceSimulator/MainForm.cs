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
        private readonly CheckBox allTrains = new CheckBox { Text = "Respond to all train IDs", Checked = true, AutoSize = true };
        private readonly CheckBox autoReply = new CheckBox { Text = "Auto-reply to 0x01", Checked = true, AutoSize = true };
        private readonly ComboBox replyResult = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 118 };
        private readonly TextBox calleeInfo = new TextBox { Text = "006015", MaxLength = 6, Width = 85 };
        private readonly CheckBox autoTextAck = new CheckBox { Text = "Auto-acknowledge 0x25", Checked = true, AutoSize = true };
        private readonly ComboBox audioFunction = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 230 };
        private readonly TextBox rawHex = new TextBox { Dock = DockStyle.Fill, Font = new Font("Consolas", 10) };
        private readonly DataGridView grid = new DataGridView();
        private readonly Label state = new Label { Text = "Not listening", AutoSize = true, ForeColor = Color.DarkRed, Padding = new Padding(5, 6, 4, 0) };
        private readonly Button start = new Button { Text = "Start listening", AutoSize = true };
        private readonly Button stop = new Button { Text = "Stop", AutoSize = true, Enabled = false };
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
            Text = "TrainVoiceAgent Train UDP Protocol Simulator";
            ClientSize = new Size(1280, 820); MinimumSize = new Size(1040, 720); StartPosition = FormStartPosition.CenterScreen;
            Font = new Font("Microsoft YaHei UI", 9F);
            replyResult.Items.AddRange(new object[] { "1 Allow", "0 Reject", "No reply" }); replyResult.SelectedIndex = 0;
            audioFunction.Items.AddRange(new object[] { "2 CCW live announcement", "4 Prerecorded announcement", "6 Driver call", "10 Passenger intercom", "11 Listen" }); audioFunction.SelectedIndex = 0;
            var layout = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 1, RowCount = 5, Padding = new Padding(8) };
            layout.RowStyles.Add(new RowStyle(SizeType.Absolute, 108)); layout.RowStyles.Add(new RowStyle(SizeType.Absolute, 115));
            layout.RowStyles.Add(new RowStyle(SizeType.Absolute, 128)); layout.RowStyles.Add(new RowStyle(SizeType.Percent, 100)); layout.RowStyles.Add(new RowStyle(SizeType.Absolute, 66));
            Controls.Add(layout);
            var network = Flow();
            network.Controls.AddRange(new Control[] { LabelOf("Bind IP"), bindIp, LabelOf("Receive port"), bindPort, LabelOf("CCW IP"), ccwIp,
                LabelOf("CCW receive port"), ccwPort, start, stop, state, LabelOf("Train ID"), trainId, LabelOf("TCCU ID"), tccuId,
                LabelOf("Driver DINT ID"), dintId, LabelOf("Passenger PI ID"), piId, LabelOf("Camera ID"), cameraId, allTrains });
            start.Click += StartListening; stop.Click += StopListening;
            layout.Controls.Add(Group("1  Network and device configuration", network), 0, 0);
            var reply = Flow(); reply.Controls.AddRange(new Control[] { autoReply, LabelOf("Reply result"), replyResult, LabelOf("Callee Info (6 ASCII)"), calleeInfo, autoTextAck,
                LabelOf("Auto-replies use the train, TCCU and sequence from the request and the CCW address above.") });
            layout.Controls.Add(Group("2  0x01 audio request auto-reply", reply), 0, 1);
            var events = Flow(); events.Controls.Add(LabelOf("Events use the train and device IDs above:"));
            events.Controls.Add(ButtonOf("Driver request 0x06", (s,e) => SendEvent(0x06, 0x01, (byte)dintId.Value, new byte[]{1,0})));
            events.Controls.Add(ButtonOf("Driver cancel 0x06", (s,e) => SendEvent(0x06, 0x01, (byte)dintId.Value, new byte[]{0,0})));
            events.Controls.Add(ButtonOf("PI activated 0x03", (s,e) => SendEvent(0x03, 0x03, (byte)piId.Value, new byte[]{1,0,0})));
            events.Controls.Add(ButtonOf("PI idle 0x03", (s,e) => SendEvent(0x03, 0x03, (byte)piId.Value, new byte[]{0,0,0})));
            events.Controls.Add(ButtonOf("PI talk 0x03", (s,e) => SendEvent(0x03, 0x03, (byte)piId.Value, new byte[]{2,0,0})));
            events.Controls.Add(ButtonOf("PI listen 0x03", (s,e) => SendEvent(0x03, 0x03, (byte)piId.Value, new byte[]{3,0,0})));
            events.Controls.Add(LabelOf("Audio function")); events.Controls.Add(audioFunction);
            events.Controls.Add(ButtonOf("Audio reset 0x02", (s,e) => SendEvent(0x02, 0x02, (byte)tccuId.Value, new byte[]{SelectedFunction(),2,0,0,0,0,0,0,0})));
            events.Controls.Add(ButtonOf("TCCU heartbeat 0x08", (s,e) => SendEvent(0x08, 0x02, (byte)tccuId.Value, new byte[]{1,0,0,0,0,0})));
            events.Controls.Add(ButtonOf("MD DI 0x09", (s,e) => SendEvent(0x09, 0x02, (byte)tccuId.Value, new byte[]{1,2,3,0})));
            events.Controls.Add(ButtonOf("MD RS422 0x0D", (s,e) => SendEvent(0x0d, 0x02, (byte)tccuId.Value, new byte[17])));
            events.Controls.Add(ButtonOf("Baggage detected 0x0C", (s,e) => SendEvent(0x0c, 0x02, (byte)tccuId.Value, new byte[]{(byte)cameraId.Value,1,0})));
            events.Controls.Add(ButtonOf("Baggage cleared 0x0C", (s,e) => SendEvent(0x0c, 0x02, (byte)tccuId.Value, new byte[]{(byte)cameraId.Value,0,0})));
            layout.Controls.Add(Group("3  Simulated train events", events), 0, 2);
            ConfigureGrid();
            var logPanel = new Panel { Dock = DockStyle.Fill }; logPanel.Controls.Add(grid);
            var toolbar = new FlowLayoutPanel { Dock = DockStyle.Top, Height = 34, FlowDirection = FlowDirection.RightToLeft };
            toolbar.Controls.Add(ButtonOf("Clear log", (s,e) => grid.Rows.Clear())); logPanel.Controls.Add(toolbar);
            layout.Controls.Add(Group("4  Message log", logPanel), 0, 3);
            var raw = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 2 }; raw.ColumnStyles.Add(new ColumnStyle(SizeType.Percent,100)); raw.ColumnStyles.Add(new ColumnStyle(SizeType.Absolute,140));
            raw.Controls.Add(rawHex, 0, 0); raw.Controls.Add(ButtonOf("Send raw HEX", (s,e) => SendRaw()), 1, 0);
            layout.Controls.Add(Group("5  Raw UDP message (hex bytes)", raw), 0, 4);
            FormClosing += (s,e) => StopSocket();
        }

        private void ConfigureGrid()
        {
            grid.Dock = DockStyle.Fill; grid.AllowUserToAddRows = false; grid.AllowUserToDeleteRows = false; grid.ReadOnly = true;
            grid.RowHeadersVisible = false; grid.SelectionMode = DataGridViewSelectionMode.FullRowSelect;
            grid.AutoSizeRowsMode = DataGridViewAutoSizeRowsMode.AllCells; grid.DefaultCellStyle.WrapMode = DataGridViewTriState.True;
            grid.Columns.Add(new DataGridViewTextBoxColumn { Name = "Time", HeaderText = "Time", Width = 90 });
            grid.Columns.Add(new DataGridViewTextBoxColumn { Name = "Direction", HeaderText = "Direction", Width = 80 });
            grid.Columns.Add(new DataGridViewTextBoxColumn { Name = "Remote", HeaderText = "Remote", Width = 140 });
            grid.Columns.Add(new DataGridViewTextBoxColumn { Name = "Summary", HeaderText = "Details / status", AutoSizeMode = DataGridViewAutoSizeColumnMode.Fill, FillWeight = 48 });
            grid.Columns.Add(new DataGridViewTextBoxColumn { Name = "Hex", HeaderText = "Raw UDP message (HEX)", AutoSizeMode = DataGridViewAutoSizeColumnMode.Fill, FillWeight = 52, DefaultCellStyle = new DataGridViewCellStyle { Font = new Font("Consolas", 9) } });
        }

        private void StartListening(object sender, EventArgs args)
        {
            IPAddress ip, target;
            if (!IPAddress.TryParse(bindIp.Text.Trim(), out ip) || ip.AddressFamily != AddressFamily.InterNetwork ||
                !IPAddress.TryParse(ccwIp.Text.Trim(), out target) || target.AddressFamily != AddressFamily.InterNetwork)
            { MessageBox.Show(this, "Enter a valid IPv4 address.", "Configuration error"); return; }
            try
            {
                var client = new UdpClient(new IPEndPoint(ip, (int)bindPort.Value));
                client.Client.ReceiveTimeout = 500;
                lock (socketLock) { socket = client; running = true; }
                receiver = new Thread(() => ReceiveLoop(client)) { IsBackground = true, Name = "TrainSimulatorUdp" }; receiver.Start();
                start.Enabled = false; stop.Enabled = true; bindIp.Enabled = false; bindPort.Enabled = false;
                state.Text = "Listening"; state.ForeColor = Color.DarkGreen;
                Log("Status", "", "UDP bound to " + ip + ":" + bindPort.Value, "");
            }
            catch (Exception ex) { MessageBox.Show(this, ex.Message, "Unable to listen"); }
        }

        private void StopListening(object sender, EventArgs args) { StopSocket(); }
        private void StopSocket()
        {
            running = false;
            lock (socketLock) { if (socket != null) { socket.Close(); socket = null; } }
            if (receiver != null && receiver.IsAlive) receiver.Join(1500); receiver = null;
            start.Enabled = true; stop.Enabled = false; bindIp.Enabled = true; bindPort.Enabled = true;
            state.Text = "Not listening"; state.ForeColor = Color.DarkRed;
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
                catch (SocketException ex) { if (ex.SocketErrorCode != SocketError.TimedOut && running) SafeLog("Receive error: " + ex.Message); }
                catch (ObjectDisposedException) { break; }
                catch (InvalidOperationException) { break; }
                catch (Exception ex) { if (running) SafeLog("Receive error: " + ex.Message); }
            }
        }
        private void HandleReceived(UdpClient client, byte[] bytes, IPEndPoint remote)
        {
            TrainFrame frame;
            try { frame = TrainProtocol.Decode(bytes); Log("Received", remote.ToString(), TrainProtocol.Describe(frame), TrainProtocol.Hex(bytes)); }
            catch (Exception ex) { Log("Received", remote.ToString(), "Invalid message: " + ex.Message, TrainProtocol.Hex(bytes)); return; }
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
            { Log("Error", "", "Callee Info must be 6 printable ASCII characters.", ""); return; }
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
                try { details = TrainProtocol.Describe(TrainProtocol.Decode(bytes)); } catch (Exception ex) { details = "Custom message (invalid frame: " + ex.Message + ")"; }
                SendBytes(bytes, details);
            } catch (Exception ex) { MessageBox.Show(this, ex.Message, "Message error"); }
        }
        private void SendBytes(byte[] bytes, string description)
        {
            IPAddress ip;
            if (!IPAddress.TryParse(ccwIp.Text.Trim(), out ip) || ip.AddressFamily != AddressFamily.InterNetwork)
            { MessageBox.Show(this, "CCW IP must be a valid IPv4 address.", "Configuration error"); return; }
            var target = new IPEndPoint(ip, (int)ccwPort.Value);
            try
            {
                lock (socketLock) { if (socket == null) throw new InvalidOperationException("Start listening first."); socket.Send(bytes, bytes.Length, target); }
                Log("Sent", target.ToString(), description, TrainProtocol.Hex(bytes));
            }
            catch (Exception ex) { Log("Error", target.ToString(), "Send failed: " + ex.Message, TrainProtocol.Hex(bytes)); }
        }
        private void SafeLog(string message) { try { if (!IsDisposed && IsHandleCreated) BeginInvoke((Action)(() => Log("Error", "", message, ""))); } catch (InvalidOperationException) {} }
        private void Log(string direction, string remote, string summary, string hex)
        {
            if (grid.Rows.Count >= MaxRows) grid.Rows.RemoveAt(0);
            int row = grid.Rows.Add(DateTime.Now.ToString("HH:mm:ss.fff"), direction, remote, summary, hex);
            if (direction == "Error" || summary.StartsWith("Invalid message")) grid.Rows[row].DefaultCellStyle.ForeColor = Color.Firebrick;
            else if (direction == "Sent") grid.Rows[row].DefaultCellStyle.ForeColor = Color.RoyalBlue;
            if (grid.Rows.Count > 0) grid.FirstDisplayedScrollingRowIndex = grid.Rows.Count - 1;
        }
    }
}
