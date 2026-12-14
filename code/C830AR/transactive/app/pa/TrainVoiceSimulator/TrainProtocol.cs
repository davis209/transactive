using System;
using System.Linq;
using System.Text;

namespace TrainVoiceSimulator
{
    internal sealed class TrainFrame
    {
        public byte SourceTrain, DestinationTrain, SourceIndex, SourceType, DestinationIndex, DestinationType, Type, Sequence;
        public byte[] Data = new byte[0];
    }

    internal static class TrainProtocol
    {
        public static byte[] Encode(TrainFrame frame)
        {
            if (frame == null || frame.Data == null || frame.Data.Length > 65533) throw new ArgumentException("Invalid message length");
            int len = frame.Data.Length + 2;
            var bytes = new byte[len + 11];
            bytes[0] = 2; bytes[1] = frame.SourceTrain; bytes[2] = frame.DestinationTrain;
            bytes[3] = frame.SourceIndex; bytes[4] = frame.SourceType;
            bytes[5] = frame.DestinationIndex; bytes[6] = frame.DestinationType;
            bytes[7] = (byte)len; bytes[8] = (byte)(len >> 8); bytes[9] = frame.Type; bytes[10] = frame.Sequence;
            Array.Copy(frame.Data, 0, bytes, 11, frame.Data.Length);
            byte bcc = 0; for (int i = 1; i < bytes.Length - 2; i++) bcc ^= bytes[i];
            bytes[bytes.Length - 2] = 3; bytes[bytes.Length - 1] = bcc;
            return bytes;
        }

        public static TrainFrame Decode(byte[] bytes)
        {
            if (bytes == null || bytes.Length < 13 || bytes[0] != 2) throw new FormatException("Invalid frame header or length");
            int len = bytes[7] | (bytes[8] << 8);
            if (len < 2 || bytes.Length != len + 11 || bytes[bytes.Length - 2] != 3) throw new FormatException("Length or ETX mismatch");
            byte bcc = 0; for (int i = 1; i < bytes.Length - 2; i++) bcc ^= bytes[i];
            if (bcc != bytes[bytes.Length - 1]) throw new FormatException("BCC check failed");
            return new TrainFrame { SourceTrain = bytes[1], DestinationTrain = bytes[2], SourceIndex = bytes[3], SourceType = bytes[4],
                DestinationIndex = bytes[5], DestinationType = bytes[6], Type = bytes[9], Sequence = bytes[10],
                Data = bytes.Skip(11).Take(len - 2).ToArray() };
        }

        public static string Hex(byte[] bytes) { return BitConverter.ToString(bytes).Replace('-', ' '); }
        public static byte[] ParseHex(string value)
        {
            string normalized = new string(value.Where(c => !char.IsWhiteSpace(c) && c != '-' && c != ':').ToArray());
            if (normalized.Length == 0 || normalized.Length % 2 != 0) throw new FormatException("Enter an even number of hexadecimal digits");
            var result = new byte[normalized.Length / 2];
            for (int i = 0; i < result.Length; i++) result[i] = Convert.ToByte(normalized.Substring(i * 2, 2), 16);
            return result;
        }
        public static string Describe(TrainFrame f)
        {
            string common = string.Format("Train:{0}→{1}  Device:{2:X2}{3:X2}→{4:X2}{5:X2}  Type:0x{6:X2}  Sequence:{7}  Data:{8}",
                f.SourceTrain, f.DestinationTrain, f.SourceType, f.SourceIndex, f.DestinationType, f.DestinationIndex, f.Type, f.Sequence, Hex(f.Data));
            if (f.Type == 0x01 && f.Data.Length == 4) return common + string.Format("  Audio function={0} {1} additional={2}", f.Data[0], f.Data[1] == 1 ? "start" : "stop", f.Data[2]);
            if (f.Type == 0x02 && f.Data.Length == 9) return common + string.Format("  Audio function={0} result={1} CalleeInfo={2}", f.Data[0], f.Data[1], Encoding.ASCII.GetString(f.Data, 2, 6));
            if (f.Type == 0x03 && f.Data.Length == 3) return common + string.Format("  PI state={0} self-test={1}", f.Data[0], f.Data[1]);
            if (f.Type == 0x04 && f.Data.Length == 2) return common + "  PI command=" + f.Data[0];
            if (f.Type == 0x06 && f.Data.Length == 2) return common + "  Driver callback=" + f.Data[0];
            if (f.Type == 0x0a && f.Data.Length == 3) return common + string.Format("  DO0=0x{0:X2} DO1=0x{1:X2}", f.Data[0], f.Data[1]);
            if (f.Type == 0x0c && f.Data.Length == 3) return common + string.Format("  Camera={0} detected={1}", f.Data[0], f.Data[1]);
            if (f.Type == 0x25 && f.Data.Length > 0 && f.Data[0] == f.Data.Length - 1) return common + "  Text=" + Encoding.UTF8.GetString(f.Data, 1, f.Data[0]);
            return common;
        }
    }
}
