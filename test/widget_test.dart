import 'package:flutter_test/flutter_test.dart';
import 'package:esp32_gnav/main.dart';

void main() {
  testWidgets('ESP32 G-Nav smoke test', (WidgetTester tester) async {
    await tester.pumpWidget(const GNavApp());
    expect(find.text('ESP32 G-Nav'), findsOneWidget);
  });
}
