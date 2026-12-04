using System;
using System.Linq;
using System.Text;
using TrainVoiceSimulator;

internal static class ProtocolTests
{
    private static void Check(bool value, string message) { if (!value) throw new Exception(message); }
    private static void Invalid(byte[] bytes) { try { TrainProtocol.Decode(bytes); } catch (FormatException) { return; } throw new Exception("Invalid frame accepted"); }
    private static void Main()
    {
        byte[] expected = TrainProtocol.ParseHex("02 01 00 01 02 01 80 04 00 50 01 0A 0B 03 D7");
        var frame = new TrainFrame { SourceTrain = 1, SourceIndex = 1, SourceType = 2, DestinationIndex = 1, DestinationType = 0x80, Type = 0x50, Sequence = 1, Data = new byte[] { 10, 11 } };
        Check(TrainProtocol.Encode(frame).SequenceEqual(expected), "Wire encoding mismatch");
        var decoded = TrainProtocol.Decode(expected);
        Check(decoded.SourceTrain == 1 && decoded.Type == 0x50 && decoded.Sequence == 1 && decoded.Data.SequenceEqual(frame.Data), "Round trip mismatch");
        byte[] bad = (byte[])expected.Clone(); bad[bad.Length - 1] ^= 1; Invalid(bad);
        bad = (byte[])expected.Clone(); bad[7]++; Invalid(bad);
        bad = (byte[])expected.Clone(); bad[bad.Length - 2] = 0; Invalid(bad);
        var utf8 = Encoding.UTF8.GetBytes("列车");
        var text = new TrainFrame { Type = 0x25, Data = new byte[] { (byte)utf8.Length }.Concat(utf8).ToArray() };
        Check(TrainProtocol.Describe(TrainProtocol.Decode(TrainProtocol.Encode(text))).Contains("列车"), "UTF-8 mismatch");
        Console.WriteLine("Protocol tests passed.");
    }
}
