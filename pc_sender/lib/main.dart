import 'dart:async';

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:shared_preferences/shared_preferences.dart';

void main() => runApp(const PcSenderApp());

class PcSenderApp extends StatelessWidget {
  const PcSenderApp({super.key});

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      title: 'Audio Sender',
      theme: ThemeData(
        useMaterial3: true,
        colorScheme: ColorScheme.fromSeed(
          seedColor: Colors.indigo,
          brightness: Brightness.dark,
        ),
      ),
      home: const SenderHome(),
    );
  }
}

class SenderHome extends StatefulWidget {
  const SenderHome({super.key});

  @override
  State<SenderHome> createState() => _SenderHomeState();
}

class _SenderHomeState extends State<SenderHome> {
  static const _channel = MethodChannel('audio_reciver/method');

  final _ipController = TextEditingController();
  final _portController = TextEditingController(text: '5005');
  bool _running = false;
  String _busy = '';
  String? _lastError;
  Map<String, dynamic> _stats = {};
  Timer? _statsTimer;

  @override
  void initState() {
    super.initState();
    _loadPrefs();
    _statsTimer = Timer.periodic(
      const Duration(milliseconds: 500),
      (_) => _pollStats(),
    );
  }

  @override
  void dispose() {
    _statsTimer?.cancel();
    _ipController.dispose();
    _portController.dispose();
    super.dispose();
  }

  Future<void> _loadPrefs() async {
    final p = await SharedPreferences.getInstance();
    final ip = p.getString('target_ip') ?? '';
    final port = p.getInt('target_port') ?? 5005;
    setState(() {
      _ipController.text = ip;
      _portController.text = port.toString();
    });
  }

  Future<void> _savePrefs(String ip, int port) async {
    final p = await SharedPreferences.getInstance();
    await p.setString('target_ip', ip);
    await p.setInt('target_port', port);
  }

  Future<void> _pollStats() async {
    try {
      final s = await _channel.invokeMethod<dynamic>('stats');
      if (s is Map && mounted) {
        setState(() => _stats = Map<String, dynamic>.from(s));
      }
    } catch (_) {}
  }

  bool _validIp(String s) {
    final parts = s.split('.');
    if (parts.length != 4) return false;
    for (final p in parts) {
      final n = int.tryParse(p);
      if (n == null || n < 0 || n > 255) return false;
    }
    return true;
  }

  Future<void> _toggle() async {
    if (_busy.isNotEmpty) return;
    if (_running) {
      setState(() => _busy = 'Stopping…');
      try {
        await _channel.invokeMethod('stop');
      } on PlatformException catch (e) {
        _snack('Stop failed: ${e.message}');
      }
      setState(() {
        _running = false;
        _busy = '';
      });
      return;
    }

    final ip = _ipController.text.trim();
    final port = int.tryParse(_portController.text.trim());
    if (!_validIp(ip)) {
      _snack('Enter the phone\'s IPv4 address (e.g. 192.168.1.42)');
      return;
    }
    if (port == null || port < 1 || port > 65535) {
      _snack('Enter a valid port (1–65535)');
      return;
    }

    setState(() {
      _busy = 'Starting…';
      _lastError = null;
    });
    try {
      final err = await _channel.invokeMethod<String>('start', {
        'ip': ip,
        'port': port,
      });
      final ok = err == null || err.isEmpty;
      setState(() {
        _running = ok;
        _busy = '';
        _lastError = ok ? null : err;
      });
      if (ok) {
        await _savePrefs(ip, port);
      } else {
        _snack('Could not start: $err');
      }
    } on PlatformException catch (e) {
      setState(() {
        _busy = '';
        _lastError = e.message;
      });
      _snack('Start failed: ${e.message}');
    }
  }

  void _snack(String m) {
    ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text(m)));
  }

  @override
  Widget build(BuildContext context) {
    final packets = (_stats['packetsSent'] ?? 0) as num;
    final bytes = (_stats['bytesSent'] ?? 0) as num;
    final capErr = (_stats['captureErrors'] ?? 0) as num;
    final sendErr = (_stats['sendErrors'] ?? 0) as num;
    final sampleRate = (_stats['sampleRate'] ?? 0) as num;
    final channels = (_stats['channels'] ?? 0) as num;

    final statusText = !_running
        ? 'Idle'
        : (packets > 0 ? 'Streaming' : 'Starting capture…');
    final statusColor = !_running
        ? Colors.grey
        : (packets > 0 ? Colors.greenAccent : Colors.orange);

    final rateOk = !_running || sampleRate == 48000;

    return Scaffold(
      appBar: AppBar(title: const Text('Audio Sender (Windows)')),
      body: Center(
        child: ConstrainedBox(
          constraints: const BoxConstraints(maxWidth: 640),
          child: SingleChildScrollView(
            padding: const EdgeInsets.all(20),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                Row(
                  children: [
                    Icon(Icons.circle, size: 14, color: statusColor),
                    const SizedBox(width: 8),
                    Text(
                      statusText,
                      style: const TextStyle(
                          fontSize: 16, fontWeight: FontWeight.w600),
                    ),
                  ],
                ),
                const SizedBox(height: 20),
                TextField(
                  controller: _ipController,
                  enabled: !_running,
                  decoration: const InputDecoration(
                    labelText: 'Phone IP',
                    hintText: '192.168.1.42',
                    border: OutlineInputBorder(),
                  ),
                ),
                const SizedBox(height: 12),
                TextField(
                  controller: _portController,
                  enabled: !_running,
                  keyboardType: TextInputType.number,
                  decoration: const InputDecoration(
                    labelText: 'Port',
                    border: OutlineInputBorder(),
                  ),
                ),
                const SizedBox(height: 16),
                FilledButton.icon(
                  onPressed: _busy.isNotEmpty ? null : _toggle,
                  icon: Icon(_running ? Icons.stop : Icons.play_arrow),
                  label: Text(_busy.isNotEmpty
                      ? _busy
                      : (_running ? 'Stop streaming' : 'Start streaming')),
                  style: FilledButton.styleFrom(
                    minimumSize: const Size.fromHeight(52),
                  ),
                ),
                if (_lastError != null) ...[
                  const SizedBox(height: 12),
                  Container(
                    padding: const EdgeInsets.all(12),
                    decoration: BoxDecoration(
                      color: Colors.red.withOpacity(0.15),
                      border: Border.all(color: Colors.redAccent),
                      borderRadius: BorderRadius.circular(6),
                    ),
                    child: Text(_lastError!,
                        style: const TextStyle(color: Colors.redAccent)),
                  ),
                ],
                const SizedBox(height: 24),
                if (_running) ...[
                  _statRow('Packets sent', packets.toString()),
                  _statRow(
                    'Data sent',
                    '${(bytes / 1024 / 1024).toStringAsFixed(2)} MB',
                  ),
                  _statRow('Capture errors', capErr.toString()),
                  _statRow('Send errors', sendErr.toString()),
                  _statRow(
                    'Capture format',
                    sampleRate == 0
                        ? '—'
                        : '${sampleRate.toInt()} Hz · $channels ch',
                  ),
                  if (!rateOk) ...[
                    const SizedBox(height: 12),
                    Container(
                      padding: const EdgeInsets.all(12),
                      decoration: BoxDecoration(
                        color: Colors.amber.withOpacity(0.15),
                        border: Border.all(color: Colors.amberAccent),
                        borderRadius: BorderRadius.circular(6),
                      ),
                      child: const Text(
                        'Your Windows audio output is not running at 48000 Hz. '
                        'The receiver expects 48000 Hz. Right-click the speaker '
                        'icon → Sound settings → your output device → Advanced '
                        '→ set Default Format to 48000 Hz, 16-bit.',
                        style: TextStyle(color: Colors.amberAccent),
                      ),
                    ),
                  ],
                ],
                const SizedBox(height: 24),
                const Text(
                  'Launch the Android app on your phone, note its IP, and '
                  'enter it above. Both devices must be on the same Wi-Fi. '
                  'Windows Firewall may prompt you: allow access on '
                  'private networks.\n'
                  'Closing this window keeps streaming in the background and '
                  'tucks the app into the system tray. Right-click the tray '
                  'icon and choose Quit to exit fully.',
                  style: TextStyle(color: Colors.white60, fontSize: 12),
                ),
              ],
            ),
          ),
        ),
      ),
    );
  }

  Widget _statRow(String k, String v) => Padding(
        padding: const EdgeInsets.symmetric(vertical: 2),
        child: Row(
          children: [
            SizedBox(
                width: 160,
                child: Text(k,
                    style: const TextStyle(color: Colors.white70))),
            Expanded(
              child: Text(v,
                  style: const TextStyle(fontFamily: 'monospace')),
            ),
          ],
        ),
      );
}
