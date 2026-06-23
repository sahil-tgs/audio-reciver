import 'dart:async';
import 'dart:io';

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

void main() => runApp(const AudioReceiverApp());

class AudioReceiverApp extends StatelessWidget {
  const AudioReceiverApp({super.key});

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      title: 'Audio Receiver',
      theme: ThemeData(
        useMaterial3: true,
        colorScheme: ColorScheme.fromSeed(
          seedColor: Colors.indigo,
          brightness: Brightness.dark,
        ),
      ),
      home: const ReceiverHome(),
    );
  }
}

class ReceiverHome extends StatefulWidget {
  const ReceiverHome({super.key});

  @override
  State<ReceiverHome> createState() => _ReceiverHomeState();
}

class _ReceiverHomeState extends State<ReceiverHome> {
  static const _channel = MethodChannel('audio_reciver/method');

  final _portController = TextEditingController(text: '5005');
  bool _running = false;
  String _busy = '';
  List<String> _localIps = [];
  Map<String, dynamic> _stats = {};
  Timer? _statsTimer;
  DateTime? _startedAt;

  @override
  void initState() {
    super.initState();
    _refreshIps();
    _syncRunning();
    _channel.invokeMethod('requestNotificationPermission').catchError((_) {});
    _statsTimer = Timer.periodic(
      const Duration(milliseconds: 500),
      (_) => _pollStats(),
    );
  }

  // Playback now lives in a foreground service, so it can already be running
  // when the UI (re)opens after being backgrounded or swiped away. Reflect that.
  Future<void> _syncRunning() async {
    try {
      final r = await _channel.invokeMethod<bool>('isRunning');
      if (r == true && mounted) {
        setState(() {
          _running = true;
          _startedAt = DateTime.now().subtract(const Duration(seconds: 10));
        });
      }
    } catch (_) {}
  }

  @override
  void dispose() {
    _statsTimer?.cancel();
    _portController.dispose();
    super.dispose();
  }

  Future<void> _refreshIps() async {
    try {
      final ifaces = await NetworkInterface.list(
        includeLoopback: false,
        type: InternetAddressType.IPv4,
      );
      final ips = <String>[];
      for (final i in ifaces) {
        for (final a in i.addresses) {
          ips.add('${a.address}  (${i.name})');
        }
      }
      if (mounted) setState(() => _localIps = ips);
    } catch (_) {}
  }

  Future<void> _pollStats() async {
    try {
      final s = await _channel.invokeMethod<dynamic>('stats');
      if (s is! Map || !mounted) return;
      final stats = Map<String, dynamic>.from(s);
      setState(() => _stats = stats);

      // The service can stop itself (port-in-use error, or the OS killing it).
      // If the UI thinks we're running but the service isn't, reconcile.
      final svcRunning = stats['running'] == true;
      if (_running && !svcRunning) {
        final err = stats['error']?.toString();
        final withinGrace = _startedAt != null &&
            DateTime.now().difference(_startedAt!) <
                const Duration(milliseconds: 2500);
        if (err != null && err.isNotEmpty) {
          setState(() {
            _running = false;
            _busy = '';
          });
          _snack('Stopped: $err');
        } else if (!withinGrace) {
          setState(() {
            _running = false;
            _busy = '';
          });
        }
      }
    } catch (_) {}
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
    } else {
      final port = int.tryParse(_portController.text.trim());
      if (port == null || port < 1 || port > 65535) {
        _snack('Enter a valid port (1–65535)');
        return;
      }
      setState(() => _busy = 'Starting…');
      try {
        _startedAt = DateTime.now();
        final ok = await _channel.invokeMethod<bool>('start', {'port': port});
        setState(() {
          _running = ok == true;
          _busy = '';
        });
        if (ok != true) _snack('Could not start (already running?)');
      } on PlatformException catch (e) {
        setState(() => _busy = '');
        _snack('Start failed: ${e.message}');
      }
    }
  }

  void _snack(String m) {
    ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text(m)));
  }

  @override
  Widget build(BuildContext context) {
    final received = (_stats['packetsReceived'] ?? 0) as num;
    final dropped = (_stats['packetsDropped'] ?? 0) as num;
    final bytes = (_stats['bytesReceived'] ?? 0) as num;
    final ageMs = (_stats['lastPacketAgeMs'] ?? -1) as num;
    final sender = _stats['lastSenderHost']?.toString();

    final live = _running && ageMs >= 0 && ageMs < 2000;
    final statusColor =
        !_running ? Colors.grey : (live ? Colors.greenAccent : Colors.orange);
    final statusText = !_running
        ? 'Stopped'
        : (live ? 'Receiving' : 'Listening (no packets yet)');

    return Scaffold(
      appBar: AppBar(title: const Text('Audio Receiver')),
      body: SafeArea(
        child: Padding(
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
              const SizedBox(height: 24),
              Card(
                child: Padding(
                  padding: const EdgeInsets.all(16),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Row(
                        children: [
                          const Text('This device IPs',
                              style: TextStyle(fontWeight: FontWeight.w600)),
                          const Spacer(),
                          IconButton(
                            icon: const Icon(Icons.refresh, size: 20),
                            tooltip: 'Refresh',
                            onPressed: _refreshIps,
                          ),
                        ],
                      ),
                      const SizedBox(height: 4),
                      if (_localIps.isEmpty)
                        const Text('No IPv4 address found',
                            style: TextStyle(color: Colors.white54))
                      else
                        ..._localIps.map((ip) => SelectableText(
                              ip,
                              style: const TextStyle(
                                  fontFamily: 'monospace', fontSize: 14),
                            )),
                    ],
                  ),
                ),
              ),
              const SizedBox(height: 12),
              TextField(
                controller: _portController,
                enabled: !_running,
                keyboardType: TextInputType.number,
                decoration: const InputDecoration(
                  labelText: 'Listen port',
                  border: OutlineInputBorder(),
                ),
              ),
              const SizedBox(height: 16),
              FilledButton.icon(
                onPressed: _busy.isNotEmpty ? null : _toggle,
                icon: Icon(_running ? Icons.stop : Icons.play_arrow),
                label: Text(_busy.isNotEmpty
                    ? _busy
                    : (_running ? 'Stop listening' : 'Start listening')),
                style: FilledButton.styleFrom(
                  minimumSize: const Size.fromHeight(52),
                ),
              ),
              const SizedBox(height: 24),
              if (_running) ...[
                _statRow('Sender', sender ?? '—'),
                _statRow('Packets received', received.toString()),
                _statRow('Packets dropped', dropped.toString()),
                _statRow('Data received',
                    '${(bytes / 1024 / 1024).toStringAsFixed(2)} MB'),
                _statRow(
                  'Last packet',
                  ageMs < 0 ? '—' : '${ageMs.toInt()} ms ago',
                ),
              ],
              const Spacer(),
              const Text(
                'On the Windows PC, enter this phone’s IP and port, then '
                'press Start. Keep both devices on the same Wi-Fi.\n'
                'Playback keeps running in the background; you can lock the '
                'screen or switch apps. Tap Stop here or in the notification '
                'to end it.',
                style: TextStyle(color: Colors.white60, fontSize: 12),
              ),
            ],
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
