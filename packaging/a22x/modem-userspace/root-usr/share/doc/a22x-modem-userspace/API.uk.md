# A22x modem API — контракт двох SIM (версія d18, 15.12.2026)

Основа — ModemManager-сумісний API на системній шині (`org.freedesktop.ModemManager1`), який надає `a22x-modemd`. Гарантії нижче — для конфігурації **PERSIM** (`A22X_PERSIM=1` + `A22X_SIM2_AUTOMATIC=1`). PASS = фізично на A22x; OFFLINE = host-тест.

## 1. Ідентичність слотів
| Об'єкт | Слот | Як перевірити |
|---|---|---|
| `/org/freedesktop/ModemManager1/Modem/0` | SIM1 | `Modem.Model` без «SIM 2»; `Modem.Sim` → `/SIM/0` |
| `/org/freedesktop/ModemManager1/Modem/1` | SIM2 | `Modem.Model` = `MT6833 · SIM 2`, `Plugin` = `a22x-ipc1`; з `A22X_SIM2_NMDEV=1`: `PrimaryPort` = `a22x-sim2`, `DeviceIdentifier` = `a22x-slot2` |
Номер у шляху сам по собі не є номером слота. `Modem/1` зникає без SIM2/у польоті й повертається після READY; Call/Sms, створені до заміни картки, після неї відхиляються (`WrongState`).

## 2. Операції за SIM
| Функція | SIM1 | SIM2 | Гарантія | Доказ |
|---|---|---|---|---|
| Вихідний дзвінок | `Modem/0` `Voice.CreateCall` | `Modem/1` `Voice.CreateCall` | лише своя SIM; CreateCall одразу набирає; `Call.Start` на власному dialing/ringing-out — успішний no-op | PASS (SIM2) |
| Вхідний дзвінок | `CallAdded` на `Modem/0` | `CallAdded` на `Modem/1` | лише на модемі своєї SIM; Accept/Hangup через його об'єкт | PASS (SIM2) |
| Вихідне SMS | `Modem/0` `Messaging.Create`+`Sms.Send` | `Modem/1` те саме | SIM фіксується при Create; недоступна → `WrongState`, без переходу | PASS (SIM2) |
| Вхідне SMS | `Messaging.Added` на `Modem/0` | на `Modem/1` | джерело з модуля (inbox2 → `.sim1/.sim2.hex`); дедуп окремо по SIM | PASS (SIM2→SIM2, 1 запис) |
| USSD | `Modem/0` `Modem3gpp.Ussd.*` | `Modem/1` `Modem3gpp.Ussd.*` | завжди своя SIM; USSI лише SIM1 | PASS (обидві) |
| Мобільні дані | NM `a22x-sim1` (Bearer Modem/0) | NM `a22x-sim2` (Bearer Modem/1) | одна активна SIM (DDS); вибір — метрика NM-профілю з `gsm.sim-id` `a22x-slot1/2` | PASS |
| Звук дзвінка | `org.a22x.CallAudio` на `/org/freedesktop/ModemManager1`: `SetSpeaker/SetMute/SetBluetooth(b)`; `Speaker/Mute/BluetoothActive/BluetoothRequested/BluetoothBlocked` | — | для поточного дзвінка; авто-Bluetooth для HFP-гарнітури | HFP USER_CONFIRMED; авто: негатив PASS, позитив NOT_RUN |

## 3. Типові переваги
| Файл | Дія |
|---|---|
| `/etc/a22x/voice-sim` (1/2) | SIM єдиної IMS-реєстрації (VoLTE); Modem/0 не перенаправляє |
| `/etc/a22x/sms-sim` (1/2) | лише legacy: SIM для SMS, створених на Modem/0 |
| `/etc/a22x/data-sim` (1/2) | SIM даних; GNOME Settings оновлює через метрики NM |
`A22X_PERSIM_LEGACY_SMS=send` — для стокового Chatty 0.8.7 (слухає всі модеми, надсилає через перший): вхідні тільки на своєму модемі, Create на Modem/0 — через `sms-sim`. `=1` (дзеркало SIM2 на Modem/0) зі стоковим Chatty дає дублі — не використовувати.

## 4. Чого API не обіцяє
- DSDA (дві розмови одночасно), два одночасні data bearer, dual-IMS — не реалізовано (DSDS, спільний RF).
- Доступність іншої SIM для вхідних під час розмови — NOT_RUN.
- VoLTE SIM2 залежить від мережі (Vodafone UA у роумінгу IMS відхиляє — NETWORK_LIMITATION; Telekom — PASS 14.12).

## 5. Приклади
```sh
for m in $(mmcli -L | grep -o 'Modem/[0-9]*' | cut -d/ -f2); do mmcli -m $m | grep -q 'SIM 2' && echo "SIM2 = Modem/$m"; done
mmcli -m 1 --voice-create-call='number=+49...'            # дзвінок через SIM2
mmcli -m 1 --messaging-create-sms='number=+49...,text=hi'; mmcli -s <N> --send
mmcli -m 1 --3gpp-ussd-initiate='*101#'
```
```python
from gi.repository import Gio, GLib
bus = Gio.bus_get_sync(Gio.BusType.SYSTEM)
def ev(conn, sender, path, iface, signal, params, *_):
    print('SIM2' if path.endswith('/1') else 'SIM1', signal, params.unpack()[0])
for sig, iface in (('Added', 'org.freedesktop.ModemManager1.Modem.Messaging'),
                   ('CallAdded', 'org.freedesktop.ModemManager1.Modem.Voice')):
    bus.signal_subscribe('org.freedesktop.ModemManager1', iface, sig, None, None, 0, ev)
GLib.MainLoop().run()
```

## 6. Матриця застосунків (V4 §5)
| Застосунок | API | Функція | Доказ | Обмеження / клас |
|---|---|---|---|---|
| GNOME Calls 48.2 | MM Voice обох модемів | вхідні/вихідні SIM1/SIM2 | backend PASS (mmcli) | вибір лінії в UI — NOT_RUN (візуально) |
| Chatty 0.8.7-2 (D3) | MM Messaging | вхідні обох SIM; вихідні через `sms-sim` | PASS (вхідні 1 раз) | вибору SIM у UI немає → APP_LIMITATION; патч D17 979fd549 — NOT_RUN |
| GNOME Settings 48 + NM 1.52 | NM `a22x-sim1/2`, `gsm.sim-id` | SIM для інтернету, «Мобільні дані» | NM-операції PASS | вигляд панелі NOT_RUN |
| mmcli 1.24 | MM | усе вище | PASS | — |
| Plasma Dialer / Spacebar | MM | — | NOT_RUN | — |
| oFono-клієнти (Lomiri) | oFono | — | NOT_RUN | ADAPTER_GAP |
