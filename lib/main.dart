import 'dart:async';
import 'dart:convert';
import 'package:flutter/material.dart';
import 'package:flutter_blue_plus/flutter_blue_plus.dart';
import 'package:flutter_map/flutter_map.dart';
import 'package:geolocator/geolocator.dart';
import 'package:http/http.dart' as http;
import 'package:latlong2/latlong.dart';
import 'package:wakelock_plus/wakelock_plus.dart';

void main() => runApp(const GNavApp());

class GNavApp extends StatelessWidget {
  const GNavApp({super.key});

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      debugShowCheckedModeBanner: false,
      title: 'ESP32 G-Nav',
      theme: ThemeData.dark(useMaterial3: true).copyWith(
        colorScheme: ColorScheme.fromSeed(
          seedColor: Colors.blueAccent,
          brightness: Brightness.dark,
        ),
      ),
      home: const NavHomePage(),
    );
  }
}

class RouteStep {
  final LatLng loc;
  final int dir;
  final String road;
  final double distance;
  final double duration;

  const RouteStep({
    required this.loc,
    required this.dir,
    required this.road,
    required this.distance,
    required this.duration,
  });
}

class PlaceSuggestion {
  final String title;
  final String subtitle;
  final LatLng point;

  const PlaceSuggestion({
    required this.title,
    required this.subtitle,
    required this.point,
  });
}

class NavHomePage extends StatefulWidget {
  const NavHomePage({super.key});

  @override
  State<NavHomePage> createState() => _NavHomePageState();
}

class _NavHomePageState extends State<NavHomePage> {
  static const String targetName = 'ESP32_LCD';
  static const String svcUuid = '6e400001-b5a3-f393-e0a9-e50e24dcca9e';
  static const String rxUuid = '6e400002-b5a3-f393-e0a9-e50e24dcca9e';

  final MapController _mapCtrl = MapController();
  final TextEditingController _searchCtrl = TextEditingController();

  // BLE state & sequential write chain
  BluetoothDevice? _device;
  BluetoothCharacteristic? _rxChar;
  StreamSubscription<BluetoothConnectionState>? _connSub;
  Future<void> _bleWriteChain = Future<void>.value();
  bool _bleConnecting = false;
  bool _bleReady = false;

  // Map & GPS state
  bool _mapReady = false;
  LatLng _curPos = const LatLng(10.7769, 106.7009);
  LatLng? _destPos;
  List<LatLng> _routePts = [];
  List<RouteStep> _steps = [];
  List<PlaceSuggestion> _suggestions = [];
  int _stepIdx = 0;
  double _speedKmh = 0;
  int _speedLimit = 60;
  bool _darkMap = true;
  bool _camAlert = false;
  bool _navRunning = false;
  bool _simRunning = false;
  String _statusText = 'Cham ban do hoac tim diem den';

  // HUD preview state
  int _hudDir = 0;
  String _hudDist = '---';
  String _hudRoad = 'Chua chon lo trinh';
  String _hudEta = '--:--';
  String _hudDur = '-- phut';

  StreamSubscription<Position>? _gpsSub;
  Timer? _simTimer;
  Timer? _searchDebounce;
  DateTime _lastBleSend = DateTime.fromMillisecondsSinceEpoch(0);

  @override
  void initState() {
    super.initState();
    _initGps();
  }

  @override
  void dispose() {
    _searchDebounce?.cancel();
    _stopNavigation(sendStop: false);
    _gpsSub?.cancel();
    _connSub?.cancel();
    _device?.disconnect();
    _searchCtrl.dispose();
    super.dispose();
  }

  void _safeMoveMap(LatLng center, double zoom) {
    if (!_mapReady) return;
    try {
      _mapCtrl.move(center, zoom);
    } catch (_) {}
  }

  // ==================== BO DAU TIENG VIET & DINH DANG ====================
  String _stripVN(String input) {
    const src =
        'àáạảãâầấậẩẫăằắặẳẵèéẹẻẽêềếệểễìíịỉĩòóọỏõôồốộổỗơờớợởỡùúụủũưừứựửữỳýỵỷỹđ'
        'ÀÁẠẢÃÂẦẤẬẨẪĂẰẮẶẲẴÈÉẸẺẼÊỀẾỆỂỄÌÍỊỈĨÒÓỌỎÕÔỒỐỘỔỖƠỜỚỢỞỠÙÚỤỦŨƯỪỨỰỬỮỲÝỴỶỸĐ';
    const dst =
        'aaaaaaaaaaaaaaaaaeeeeeeeeeeeiiiiiooooooooooooooooouuuuuuuuuuuyyyyyd'
        'AAAAAAAAAAAAAAAAAEEEEEEEEEEEIIIIIOOOOOOOOOOOOOOOOOUUUUUUUUUUUYYYYYD';
    final buf = StringBuffer();
    for (int i = 0; i < input.length; i++) {
      final ch = input[i];
      final idx = src.indexOf(ch);
      if (idx >= 0) {
        buf.write(dst[idx]);
      } else if (ch.codeUnitAt(0) >= 32 &&
          ch.codeUnitAt(0) < 127 &&
          ch != '|') {
        buf.write(ch);
      } else if (ch == '|') {
        buf.write(' ');
      }
    }
    return buf.toString().trim();
  }

  String _fmtDist(double meters) {
    if (meters < 1000) {
      final r = (meters / 10).round() * 10;
      return '${r < 10 ? 0 : r} m';
    }
    return '${(meters / 1000).toStringAsFixed(1)} km';
  }

  String _fmtDur(double sec) {
    final mins = (sec / 60).ceil();
    if (mins <= 0) return 'Den noi';
    if (mins == 1) return '1 phut';
    if (mins < 60) return '$mins phut';
    return '${mins ~/ 60}g${mins % 60}p';
  }

  String _fmtEta(double sec) {
    final t = DateTime.now().add(Duration(seconds: sec.round()));
    return '${t.hour.toString().padLeft(2, '0')}:${t.minute.toString().padLeft(2, '0')}';
  }

  int _mapOsrmDir(String type, String mod) {
    final t = type.toLowerCase();
    final m = mod.toLowerCase();
    if (t == 'arrive') return 7;
    if (t == 'roundabout' ||
        t == 'rotary' ||
        t == 'exit roundabout' ||
        t == 'exit rotary') {
      return 6;
    }
    if (m == 'uturn') return 5;
    if (m == 'slight left') return 1;
    if (m == 'slight right') return 2;
    if (m.contains('left')) return 3;
    if (m.contains('right')) return 4;
    return 0;
  }

  IconData _dirIcon(int dir) {
    switch (dir % 8) {
      case 1:
        return Icons.turn_slight_left;
      case 2:
        return Icons.turn_slight_right;
      case 3:
        return Icons.turn_left;
      case 4:
        return Icons.turn_right;
      case 5:
        return Icons.u_turn_left;
      case 6:
        return Icons.roundabout_right;
      case 7:
        return Icons.place;
      default:
        return Icons.straight;
    }
  }

  // ==================== KET NOI & GUI BLE NORDIC UART ====================
  Future<void> _connectBle() async {
    if (_bleReady) {
      await _device?.disconnect();
      return;
    }

    if (await FlutterBluePlus.isSupported == false) {
      setState(() {
        _bleConnecting = false;
        _statusText = 'Thiet bi nay khong ho tro Bluetooth BLE!';
      });
      return;
    }

    final adapterState = await FlutterBluePlus.adapterState.first.timeout(
      const Duration(seconds: 2),
      onTimeout: () => BluetoothAdapterState.unknown,
    );
    if (adapterState == BluetoothAdapterState.off) {
      setState(() {
        _bleConnecting = false;
        _statusText = 'Hay bat Bluetooth tren dien thoai truoc!';
      });
      return;
    }

    setState(() {
      _bleConnecting = true;
      _statusText = 'Dang quet $targetName...';
    });

    StreamSubscription<List<ScanResult>>? sub;
    try {
      final completer = Completer<BluetoothDevice?>();
      sub = FlutterBluePlus.scanResults.listen((results) {
        for (final r in results) {
          final name = r.device.platformName.isNotEmpty
              ? r.device.platformName
              : r.advertisementData.advName;
          final hasSvc = r.advertisementData.serviceUuids.any(
            (u) => u.toString().toLowerCase().contains('6e400001'),
          );
          if (name == targetName || hasSvc) {
            if (!completer.isCompleted) {
              completer.complete(r.device);
            }
            break;
          }
        }
      });

      await FlutterBluePlus.startScan(timeout: const Duration(seconds: 6));
      final found = await completer.future.timeout(
        const Duration(seconds: 6),
        onTimeout: () => null,
      );
      await FlutterBluePlus.stopScan();
      await sub.cancel();
      sub = null;

      if (found == null) {
        if (!mounted) return;
        setState(() {
          _bleConnecting = false;
          _statusText = 'Khong tim thay $targetName. Kiem tra nguon ESP32!';
        });
        return;
      }

      _device = found;
      await _device!.connect(timeout: const Duration(seconds: 8));
      _connSub?.cancel();
      _connSub = _device!.connectionState.listen((s) {
        if (s == BluetoothConnectionState.disconnected && mounted) {
          setState(() {
            _bleReady = false;
            _rxChar = null;
            _statusText = 'Mat ket noi BLE voi ESP32';
          });
        }
      });

      BluetoothCharacteristic? foundRx;
      final services = await _device!.discoverServices();
      for (final s in services) {
        if (s.uuid.toString().toLowerCase() == svcUuid) {
          for (final c in s.characteristics) {
            if (c.uuid.toString().toLowerCase() == rxUuid) {
              foundRx = c;
              break;
            }
          }
        }
      }

      if (foundRx == null) {
        await _device!.disconnect();
        if (!mounted) return;
        setState(() {
          _bleConnecting = false;
          _statusText = 'Thiet bi khong co Nordic UART RX!';
        });
        return;
      }

      _rxChar = foundRx;
      if (!mounted) return;
      setState(() {
        _bleConnecting = false;
        _bleReady = true;
        _statusText = 'Da ket noi BLE: $targetName';
      });
      _sendBleLine('T|${_darkMap ? 1 : 0}');
      if (_navRunning) {
        _resendCurrentHud();
      }
    } catch (e) {
      await sub?.cancel();
      if (!mounted) return;
      setState(() {
        _bleConnecting = false;
        _statusText = 'Loi BLE: $e';
      });
    }
  }

  void _sendBleLine(String line) {
    if (!_bleReady || _rxChar == null) return;
    _bleWriteChain = _bleWriteChain.then((_) async {
      final rx = _rxChar;
      if (!_bleReady || rx == null) return;
      try {
        final bytes = utf8.encode('$line\n');
        final noResp = rx.properties.writeWithoutResponse;
        const mtuChunk = 20;
        for (int i = 0; i < bytes.length; i += mtuChunk) {
          final end =
              (i + mtuChunk < bytes.length) ? i + mtuChunk : bytes.length;
          await rx.write(bytes.sublist(i, end), withoutResponse: noResp);
          if (end < bytes.length) {
            await Future<void>.delayed(const Duration(milliseconds: 16));
          }
        }
      } catch (_) {}
    });
  }

  void _resendCurrentHud() {
    final roadClean = _stripVN(_hudRoad);
    final pkt = 'N|$_hudDir|$_hudDist|${roadClean.isEmpty ? 'Di thang' : roadClean}|'
        '${_speedKmh.round()}|$_speedLimit|$_hudEta|$_hudDur|${_camAlert ? 1 : 0}';
    _sendBleLine(pkt);
  }

  // ==================== GPS & TIM DUONG OSRM ====================
  Future<void> _initGps() async {
    try {
      final serviceEnabled = await Geolocator.isLocationServiceEnabled();
      if (!serviceEnabled && mounted) {
        setState(() => _statusText = 'Hay bat Vi tri (GPS) tren dien thoai');
      }

      LocationPermission perm = await Geolocator.checkPermission();
      if (perm == LocationPermission.denied) {
        perm = await Geolocator.requestPermission();
      }
      if (perm == LocationPermission.denied ||
          perm == LocationPermission.deniedForever) {
        if (mounted) {
          setState(() => _statusText = 'Can cap quyen GPS de dan duong!');
        }
        return;
      }

      try {
        final p = await Geolocator.getCurrentPosition();
        if (!mounted) return;
        setState(() => _curPos = LatLng(p.latitude, p.longitude));
        _safeMoveMap(_curPos, 16);
      } catch (_) {}

      _gpsSub = Geolocator.getPositionStream(
        locationSettings: const LocationSettings(
          accuracy: LocationAccuracy.bestForNavigation,
          distanceFilter: 2,
        ),
      ).listen((pos) {
        if (!mounted) return;
        final spd = (pos.speed > 0.3) ? pos.speed * 3.6 : 0.0;
        setState(() {
          _curPos = LatLng(pos.latitude, pos.longitude);
          _speedKmh = spd;
        });
        if (_navRunning && !_simRunning) {
          _safeMoveMap(_curPos, 17);
          _updateRealNavigation();
        }
      });
    } catch (_) {}
  }

  Future<void> _locateMe() async {
    try {
      final p = await Geolocator.getCurrentPosition();
      if (!mounted) return;
      setState(() {
        _curPos = LatLng(p.latitude, p.longitude);
        _statusText = 'Da cap nhat vi tri GPS hien tai';
      });
      _safeMoveMap(_curPos, 16);
    } catch (_) {
      if (!mounted) return;
      _safeMoveMap(_curPos, 16);
      setState(() => _statusText = 'Chua lay duoc GPS, dung toa do hien tai');
    }
  }

  void _onSearchChanged(String value) {
    _searchDebounce?.cancel();
    final q = value.trim();
    if (q.length < 2) {
      if (_suggestions.isNotEmpty) {
        setState(() => _suggestions = []);
      }
      return;
    }
    _searchDebounce = Timer(
      const Duration(milliseconds: 450),
      () => _fetchSuggestions(q),
    );
  }

  Future<void> _fetchSuggestions(String q) async {
    try {
      final uri = Uri.parse(
        'https://nominatim.openstreetmap.org/search'
        '?format=json&limit=5&countrycodes=vn&q=${Uri.encodeComponent(q)}',
      );
      final res = await http.get(
        uri,
        headers: const {
          'User-Agent': 'ESP32GNavApp/1.0 (com.esp32.gnav)',
          'Accept-Language': 'vi',
        },
      );
      if (!mounted || res.statusCode != 200) return;
      final list = jsonDecode(res.body) as List;
      final items = list.map((raw) {
        final display = (raw['display_name'] as String? ?? '').trim();
        final parts = display.split(',');
        final title = parts.isNotEmpty ? parts.first.trim() : q;
        final sub = parts.take(3).map((e) => e.trim()).join(', ');
        return PlaceSuggestion(
          title: title,
          subtitle: sub,
          point: LatLng(
            double.parse(raw['lat'].toString()),
            double.parse(raw['lon'].toString()),
          ),
        );
      }).toList();
      setState(() => _suggestions = items);
    } catch (_) {}
  }

  Future<void> _searchDestination() async {
    final q = _searchCtrl.text.trim();
    if (q.isEmpty) return;
    FocusScope.of(context).unfocus();
    setState(() {
      _suggestions = [];
      _statusText = 'Dang tim "$q"...';
    });
    try {
      final uri = Uri.parse(
        'https://nominatim.openstreetmap.org/search'
        '?format=json&limit=1&countrycodes=vn&q=${Uri.encodeComponent(q)}',
      );
      final res = await http.get(
        uri,
        headers: const {
          'User-Agent': 'ESP32GNavApp/1.0 (com.esp32.gnav)',
          'Accept-Language': 'vi',
        },
      );
      final list = jsonDecode(res.body) as List;
      if (list.isEmpty) {
        if (!mounted) return;
        setState(() => _statusText = 'Khong tim thay dia chi nay');
        return;
      }
      final lat = double.parse(list[0]['lat'].toString());
      final lon = double.parse(list[0]['lon'].toString());
      await _setDestination(LatLng(lat, lon));
    } catch (e) {
      if (!mounted) return;
      setState(() => _statusText = 'Loi tim kiem: $e');
    }
  }

  Future<void> _setDestination(LatLng dest) async {
    FocusScope.of(context).unfocus();
    setState(() {
      _suggestions = [];
      _destPos = dest;
      _statusText = 'Dang tinh lo trinh OSRM...';
    });
    try {
      final url = 'https://router.project-osrm.org/route/v1/driving/'
          '${_curPos.longitude},${_curPos.latitude};${dest.longitude},${dest.latitude}'
          '?overview=full&geometries=geojson&steps=true';
      final res = await http.get(Uri.parse(url));
      final data = jsonDecode(res.body) as Map<String, dynamic>;
      final routes = data['routes'] as List?;
      if (routes == null || routes.isEmpty) {
        if (!mounted) return;
        setState(() => _statusText = 'Khong tim duoc duong di');
        return;
      }
      final route = routes[0] as Map<String, dynamic>;
      final coords = route['geometry']['coordinates'] as List;
      final pts = coords
          .map((c) => LatLng((c[1] as num).toDouble(), (c[0] as num).toDouble()))
          .toList();

      final rawSteps = route['legs'][0]['steps'] as List;
      final parsedSteps = <RouteStep>[];
      for (final s in rawSteps) {
        final man = s['maneuver'] as Map<String, dynamic>;
        final loc = man['location'] as List;
        final name = (s['name'] as String? ?? '').trim();
        final cleaned = _stripVN(name);
        parsedSteps.add(
          RouteStep(
            loc: LatLng((loc[1] as num).toDouble(), (loc[0] as num).toDouble()),
            dir: _mapOsrmDir(
              (man['type'] as String?) ?? '',
              (man['modifier'] as String?) ?? '',
            ),
            road: cleaned.isNotEmpty ? cleaned : 'Theo tuyen duong',
            distance: (s['distance'] as num).toDouble(),
            duration: (s['duration'] as num).toDouble(),
          ),
        );
      }

      final firstIdx = parsedSteps.length > 1 ? 1 : 0;
      final firstStep = parsedSteps[firstIdx];
      final totalDist = (route['distance'] as num).toDouble();
      final totalDur = (route['duration'] as num).toDouble();
      final initDist = Geolocator.distanceBetween(
        _curPos.latitude,
        _curPos.longitude,
        firstStep.loc.latitude,
        firstStep.loc.longitude,
      );

      if (!mounted) return;
      setState(() {
        _routePts = pts;
        _steps = parsedSteps;
        _stepIdx = firstIdx;
        _hudDir = firstStep.dir;
        _hudDist = _fmtDist(initDist);
        _hudRoad = firstStep.road;
        _hudEta = _fmtEta(totalDur);
        _hudDur = _fmtDur(totalDur);
        _statusText =
            'Lo trinh: ${_fmtDist(totalDist)} | ${_fmtDur(totalDur)} (${parsedSteps.length} buoc)';
      });
      _safeMoveMap(_curPos, 15.5);
    } catch (e) {
      if (!mounted) return;
      setState(() => _statusText = 'Loi OSRM: $e');
    }
  }

  // ==================== CHAY DAN DUONG THUC & CHAY THU ====================
  void _startRealNav() {
    if (_steps.isEmpty) {
      setState(() => _statusText = 'Hay cham ban do hoac tim diem den truoc!');
      return;
    }
    WakelockPlus.enable();
    _simTimer?.cancel();
    setState(() {
      _simRunning = false;
      _navRunning = true;
      _stepIdx = _steps.length > 1 ? 1 : 0;
      _statusText = 'Dang dan duong GPS thuc te...';
    });
    _updateRealNavigation(force: true);
  }

  void _updateRealNavigation({bool force = false}) {
    if (_steps.isEmpty) return;
    if (_stepIdx >= _steps.length) _stepIdx = _steps.length - 1;

    while (_stepIdx < _steps.length - 1) {
      final target = _steps[_stepIdx];
      final d = Geolocator.distanceBetween(
        _curPos.latitude,
        _curPos.longitude,
        target.loc.latitude,
        target.loc.longitude,
      );
      if (d < 25) {
        _stepIdx++;
      } else {
        break;
      }
    }

    final step = _steps[_stepIdx];
    final distToTurn = Geolocator.distanceBetween(
      _curPos.latitude,
      _curPos.longitude,
      step.loc.latitude,
      step.loc.longitude,
    );

    double remDur = 0;
    for (int i = _stepIdx; i < _steps.length; i++) {
      remDur += _steps[i].duration;
    }

    final distStr = (step.dir == 7 && distToTurn < 25) ? '0 m' : _fmtDist(distToTurn);
    final etaStr = _fmtEta(remDur);
    final durStr = _fmtDur(remDur);

    setState(() {
      _hudDir = step.dir;
      _hudDist = distStr;
      _hudRoad = step.road;
      _hudEta = etaStr;
      _hudDur = durStr;
    });

    final now = DateTime.now();
    if (!force && now.difference(_lastBleSend).inMilliseconds < 900) return;
    _lastBleSend = now;

    final pkt = 'N|${step.dir}|$distStr|${step.road}|'
        '${_speedKmh.round()}|$_speedLimit|$etaStr|$durStr|${_camAlert ? 1 : 0}';
    _sendBleLine(pkt);
  }

  void _startSimulation() {
    WakelockPlus.enable();
    _simTimer?.cancel();
    final demoSteps = _steps.isNotEmpty
        ? _steps
        : [
            RouteStep(
              loc: _curPos,
              dir: 5,
              road: 'Pho Tan Mai',
              distance: 450,
              duration: 180,
            ),
            RouteStep(
              loc: _curPos,
              dir: 4,
              road: 'Nguyen Thiep',
              distance: 100,
              duration: 120,
            ),
            RouteStep(
              loc: _curPos,
              dir: 0,
              road: 'Nguyen Hue Q1',
              distance: 320,
              duration: 90,
            ),
            RouteStep(
              loc: _curPos,
              dir: 3,
              road: 'Le Loi',
              distance: 150,
              duration: 60,
            ),
            RouteStep(
              loc: _curPos,
              dir: 6,
              road: 'Vong xoay loi 2',
              distance: 80,
              duration: 40,
            ),
            RouteStep(
              loc: _curPos,
              dir: 7,
              road: 'Da den dich',
              distance: 0,
              duration: 0,
            ),
          ];

    int i = 0;
    setState(() {
      _navRunning = true;
      _simRunning = true;
      _statusText = 'Dang chay thu GUI BLE len LCD...';
    });

    void tick() {
      if (!mounted) return;
      final s = demoSteps[i % demoSteps.length];
      final spd = (s.dir == 7) ? 0 : (32 + (i * 7) % 34);
      final camNow = _camAlert || (i % 3 == 0);
      final distStr = _fmtDist(s.distance);
      final etaStr = _fmtEta(s.duration);
      final durStr = _fmtDur(s.duration);

      final pkt = 'N|${s.dir}|$distStr|${s.road}|'
          '$spd|$_speedLimit|$etaStr|$durStr|${camNow ? 1 : 0}';
      _sendBleLine(pkt);
      setState(() {
        _speedKmh = spd.toDouble();
        _hudDir = s.dir;
        _hudDist = distStr;
        _hudRoad = s.road;
        _hudEta = etaStr;
        _hudDur = durStr;
        _statusText = 'Chay thu: $distStr -> ${s.road}';
      });
      i++;
    }

    tick();
    _simTimer = Timer.periodic(const Duration(seconds: 3), (_) => tick());
  }

  void _stopNavigation({bool sendStop = true}) {
    _simTimer?.cancel();
    WakelockPlus.disable();
    if (sendStop) _sendBleLine('S');
    if (mounted) {
      setState(() {
        _navRunning = false;
        _simRunning = false;
        _speedKmh = 0;
        _statusText = 'Da dung dan duong (LCD ve Mochi)';
      });
    }
  }

  // ==================== GIAO DIEN APP ====================
  @override
  Widget build(BuildContext context) {
    final tileUrl = _darkMap
        ? 'https://a.basemaps.cartocdn.com/dark_all/{z}/{x}/{y}.png'
        : 'https://tile.openstreetmap.org/{z}/{x}/{y}.png';

    return Scaffold(
      appBar: AppBar(
        title: const Text('ESP32 G-Nav', style: TextStyle(fontSize: 17)),
        actions: [
          IconButton(
            tooltip: 'Nen ban do Toi/Sang',
            icon: Icon(_darkMap ? Icons.dark_mode : Icons.light_mode),
            onPressed: () {
              setState(() => _darkMap = !_darkMap);
              _sendBleLine('T|${_darkMap ? 1 : 0}');
            },
          ),
          Padding(
            padding: const EdgeInsets.only(right: 8),
            child: FilledButton.icon(
              style: FilledButton.styleFrom(
                backgroundColor: _bleReady ? Colors.green : Colors.blueAccent,
              ),
              onPressed: _bleConnecting ? null : _connectBle,
              icon: Icon(
                _bleReady ? Icons.bluetooth_connected : Icons.bluetooth,
                size: 18,
              ),
              label: Text(
                _bleConnecting
                    ? 'Quet...'
                    : (_bleReady ? 'BLE OK' : 'Noi LCD'),
              ),
            ),
          ),
        ],
      ),
      body: Column(
        children: [
          Padding(
            padding: const EdgeInsets.fromLTRB(10, 8, 10, 6),
            child: Row(
              children: [
                Expanded(
                  child: TextField(
                    controller: _searchCtrl,
                    onChanged: _onSearchChanged,
                    decoration: InputDecoration(
                      hintText: 'Nhap diem den (hoac cham ban do)',
                      isDense: true,
                      border: const OutlineInputBorder(),
                      suffixIcon: _searchCtrl.text.isNotEmpty
                          ? IconButton(
                              icon: const Icon(Icons.clear, size: 18),
                              onPressed: () {
                                _searchCtrl.clear();
                                setState(() => _suggestions = []);
                              },
                            )
                          : null,
                    ),
                    onSubmitted: (_) => _searchDestination(),
                  ),
                ),
                const SizedBox(width: 6),
                IconButton.filled(
                  tooltip: 'Tim kiem',
                  onPressed: _searchDestination,
                  icon: const Icon(Icons.search),
                ),
                const SizedBox(width: 4),
                IconButton.filledTonal(
                  tooltip: 'Vi tri GPS hien tai',
                  onPressed: _locateMe,
                  icon: const Icon(Icons.my_location),
                ),
              ],
            ),
          ),
          Expanded(
            child: Stack(
              children: [
                FlutterMap(
                  mapController: _mapCtrl,
                  options: MapOptions(
                    initialCenter: _curPos,
                    initialZoom: 16,
                    onMapReady: () => _mapReady = true,
                    onTap: (_, latLng) => _setDestination(latLng),
                  ),
                  children: [
                    TileLayer(
                      urlTemplate: tileUrl,
                      userAgentPackageName: 'com.esp32.gnav',
                    ),
                    if (_routePts.isNotEmpty)
                      PolylineLayer(
                        polylines: [
                          Polyline(
                            points: _routePts,
                            strokeWidth: 5,
                            color: Colors.blueAccent,
                          ),
                        ],
                      ),
                    MarkerLayer(
                      markers: [
                        Marker(
                          point: _curPos,
                          width: 34,
                          height: 34,
                          child: const Icon(
                            Icons.navigation,
                            color: Colors.cyanAccent,
                            size: 30,
                          ),
                        ),
                        if (_destPos != null)
                          Marker(
                            point: _destPos!,
                            width: 36,
                            height: 36,
                            child: const Icon(
                              Icons.location_on,
                              color: Colors.redAccent,
                              size: 34,
                            ),
                          ),
                      ],
                    ),
                  ],
                ),
                if (_suggestions.isNotEmpty)
                  Positioned(
                    top: 4,
                    left: 10,
                    right: 10,
                    child: Material(
                      elevation: 8,
                      borderRadius: BorderRadius.circular(12),
                      color: const Color(0xFF151922),
                      child: ConstrainedBox(
                        constraints: const BoxConstraints(maxHeight: 210),
                        child: ListView.separated(
                          shrinkWrap: true,
                          itemCount: _suggestions.length,
                          separatorBuilder: (_, __) =>
                              const Divider(height: 1, color: Colors.white12),
                          itemBuilder: (ctx, idx) {
                            final item = _suggestions[idx];
                            return ListTile(
                              dense: true,
                              leading: const Icon(
                                Icons.place_outlined,
                                color: Colors.blueAccent,
                              ),
                              title: Text(
                                item.title,
                                maxLines: 1,
                                overflow: TextOverflow.ellipsis,
                                style: const TextStyle(
                                  fontWeight: FontWeight.w600,
                                ),
                              ),
                              subtitle: Text(
                                item.subtitle,
                                maxLines: 1,
                                overflow: TextOverflow.ellipsis,
                                style: const TextStyle(fontSize: 11),
                              ),
                              onTap: () {
                                _searchCtrl.text = item.subtitle;
                                _setDestination(item.point);
                              },
                            );
                          },
                        ),
                      ),
                    ),
                  ),
                Positioned(
                  right: 12,
                  bottom: 12,
                  child: Column(
                    children: [
                      GestureDetector(
                        onTap: () {
                          const lims = [0, 40, 50, 60, 80];
                          final next =
                              (lims.indexOf(_speedLimit) + 1) % lims.length;
                          setState(() => _speedLimit = lims[next]);
                          if (_navRunning) _resendCurrentHud();
                        },
                        child: CircleAvatar(
                          radius: 22,
                          backgroundColor: Colors.red,
                          child: CircleAvatar(
                            radius: 17,
                            backgroundColor: Colors.white,
                            child: Text(
                              _speedLimit == 0 ? 'OFF' : '$_speedLimit',
                              style: const TextStyle(
                                color: Colors.black,
                                fontWeight: FontWeight.bold,
                                fontSize: 13,
                              ),
                            ),
                          ),
                        ),
                      ),
                      const SizedBox(height: 8),
                      CircleAvatar(
                        radius: 24,
                        backgroundColor:
                            (_speedLimit > 0 && _speedKmh > _speedLimit)
                                ? Colors.red
                                : Colors.blueAccent,
                        child: Column(
                          mainAxisAlignment: MainAxisAlignment.center,
                          children: [
                            Text(
                              '${_speedKmh.round()}',
                              style: const TextStyle(
                                color: Colors.white,
                                fontWeight: FontWeight.bold,
                                fontSize: 15,
                                height: 1.0,
                              ),
                            ),
                            const Text(
                              'km/h',
                              style: TextStyle(
                                color: Colors.white70,
                                fontSize: 8,
                              ),
                            ),
                          ],
                        ),
                      ),
                    ],
                  ),
                ),
              ],
            ),
          ),
          Container(
            padding: const EdgeInsets.fromLTRB(10, 8, 10, 10),
            color: const Color(0xFF141820),
            child: SafeArea(
              top: false,
              child: Column(
                children: [
                  Container(
                    padding: const EdgeInsets.symmetric(
                      horizontal: 10,
                      vertical: 8,
                    ),
                    decoration: BoxDecoration(
                      color: Colors.black,
                      borderRadius: BorderRadius.circular(12),
                      border: Border.all(color: Colors.white12),
                    ),
                    child: Row(
                      children: [
                        Container(
                          width: 42,
                          height: 42,
                          decoration: BoxDecoration(
                            color: const Color(0xFF1E2430),
                            borderRadius: BorderRadius.circular(10),
                          ),
                          child: Icon(
                            _dirIcon(_hudDir),
                            color: _hudDir == 7
                                ? Colors.redAccent
                                : Colors.white,
                            size: 26,
                          ),
                        ),
                        const SizedBox(width: 10),
                        Expanded(
                          child: Column(
                            crossAxisAlignment: CrossAxisAlignment.start,
                            children: [
                              Row(
                                children: [
                                  Text(
                                    _hudDist,
                                    style: const TextStyle(
                                      color: Colors.amberAccent,
                                      fontSize: 17,
                                      fontWeight: FontWeight.w800,
                                    ),
                                  ),
                                  const Spacer(),
                                  Text(
                                    'ETA $_hudEta • $_hudDur',
                                    style: const TextStyle(
                                      color: Colors.white60,
                                      fontSize: 11,
                                    ),
                                  ),
                                ],
                              ),
                              const SizedBox(height: 2),
                              Text(
                                _hudRoad,
                                maxLines: 1,
                                overflow: TextOverflow.ellipsis,
                                style: const TextStyle(
                                  color: Colors.white,
                                  fontSize: 13,
                                  fontWeight: FontWeight.w600,
                                ),
                              ),
                            ],
                          ),
                        ),
                      ],
                    ),
                  ),
                  const SizedBox(height: 6),
                  Text(
                    _statusText,
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: const TextStyle(color: Colors.amber, fontSize: 12),
                  ),
                  const SizedBox(height: 8),
                  Row(
                    children: [
                      Expanded(
                        child: FilledButton.icon(
                          style: FilledButton.styleFrom(
                            backgroundColor: Colors.green,
                          ),
                          onPressed: _navRunning ? null : _startRealNav,
                          icon: const Icon(Icons.play_arrow),
                          label: const Text('Bat dau'),
                        ),
                      ),
                      const SizedBox(width: 6),
                      Expanded(
                        child: FilledButton.icon(
                          style: FilledButton.styleFrom(
                            backgroundColor: Colors.deepPurple,
                          ),
                          onPressed: _navRunning ? null : _startSimulation,
                          icon: const Icon(Icons.science),
                          label: const Text('Chay thu'),
                        ),
                      ),
                      const SizedBox(width: 6),
                      IconButton.filled(
                        style: IconButton.styleFrom(
                          backgroundColor: _camAlert
                              ? Colors.orange
                              : Colors.grey.shade800,
                        ),
                        tooltip: 'Canh bao Camera',
                        onPressed: () {
                          setState(() => _camAlert = !_camAlert);
                          if (_navRunning) _resendCurrentHud();
                        },
                        icon: const Icon(Icons.videocam),
                      ),
                      const SizedBox(width: 6),
                      IconButton.filled(
                        style: IconButton.styleFrom(
                          backgroundColor: Colors.redAccent,
                        ),
                        tooltip: 'Dung dan duong',
                        onPressed:
                            _navRunning ? () => _stopNavigation() : null,
                        icon: const Icon(Icons.stop),
                      ),
                    ],
                  ),
                ],
              ),
            ),
          ),
        ],
      ),
    );
  }
}
