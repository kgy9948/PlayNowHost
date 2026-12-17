/* Turns raw host log lines into readable problems with a fix. [English, 한국어] */
window.PNH_EXPLAIN = [
  {
    id: 'port', sev: 'bad',
    re: /(couldn'?t bind|address already in use|bind: |Failed to (start|create) (the )?(server|socket)|10048)/i,
    title: ['A network port is already in use', '네트워크 포트가 이미 사용 중'],
    fix: ['Another stream host (Sunshine, Apollo, older PlayNow Host) or GeForce Experience GameStream is holding ports 47984-48010. Stop it in services.msc, then restart PlayNow Host.',
          '다른 스트리밍 호스트(Sunshine, Apollo, 예전 PlayNow Host)나 GeForce Experience GameStream 이 47984-48010 포트를 잡고 있습니다. services.msc 에서 중지한 뒤 PlayNow Host 를 다시 시작하세요.'],
  },
  {
    id: 'gfe', sev: 'bad', re: /GameStream is still enabled/i,
    title: ['GeForce Experience GameStream is on', 'GeForce Experience GameStream 이 켜져 있음'],
    fix: ['Turn off GameStream in GeForce Experience (SHIELD tab), or uninstall it.', 'GeForce Experience 의 SHIELD 탭에서 GameStream 을 끄거나 프로그램을 제거하세요.'],
  },
  {
    id: 'encoder', sev: 'bad',
    re: /(Encoder probe failed|Unable to find display or encoder|No (working )?encoder|Failed to (initialize|create) (video )?encoder|couldn'?t find any working encoder)/i,
    title: ['No usable video encoder', '쓸 수 있는 비디오 인코더 없음'],
    fix: ['Update the GPU driver, make sure a monitor (or dummy plug / virtual display) is active, and try Encoder = Auto in Streaming settings > Video. Software encoding works on any PC but uses the CPU.',
          'GPU 드라이버를 업데이트하고, 모니터(또는 더미 플러그·가상 디스플레이)가 켜져 있는지 확인한 뒤, 스트리밍 설정 > 비디오에서 인코더를 자동으로 두세요. 소프트웨어 인코딩은 어느 PC 에서나 되지만 CPU 를 씁니다.'],
  },
  {
    id: 'capture', sev: 'warn',
    re: /(DuplicateOutput|Desktop Duplication|ACCESS_LOST|Failed to (capture|acquire next frame)|DXGI_ERROR|capture.*(timed out|failed))/i,
    title: ['Screen capture was interrupted', '화면 캡처가 끊김'],
    fix: ['Usually a UAC prompt, the lock screen, a full-screen game switching modes, or the display turning off. It recovers by itself; if it keeps happening, try Capture = WGC in Streaming settings > Video.',
          '보통 UAC 창, 잠금 화면, 전체 화면 게임의 모드 전환, 화면 꺼짐 때문입니다. 저절로 복구되며, 계속되면 스트리밍 설정 > 비디오에서 캡처 방식을 WGC 로 바꿔 보세요.'],
  },
  {
    id: 'display', sev: 'warn',
    re: /(Failed to (find|get) (the )?(display|output)|no displays? (found|available)|Display device .* not found|output_name)/i,
    title: ['The selected display was not found', '선택한 디스플레이를 찾지 못함'],
    fix: ['The monitor set in Streaming settings > Video (Display) is off or was renamed. Clear that field to use the main display.',
          '스트리밍 설정 > 비디오의 디스플레이 값에 해당하는 모니터가 꺼졌거나 이름이 바뀌었습니다. 값을 비우면 주 디스플레이를 씁니다.'],
  },
  {
    id: 'vdisplay', sev: 'warn',
    re: /(SudoVDA|virtual display).*(fail|error|not (found|installed))|Failed to create virtual display/i,
    title: ['Virtual display driver problem', '가상 디스플레이 드라이버 문제'],
    fix: ['Reinstall PlayNow Host with the SudoVDA driver selected, or turn off "Use a virtual display". Check Device Manager > Display adapters.',
          'SudoVDA 드라이버를 선택해 PlayNow Host 를 다시 설치하거나 "가상 디스플레이 사용"을 끄세요. 장치 관리자 > 디스플레이 어댑터를 확인하세요.'],
  },
  {
    id: 'audio', sev: 'warn',
    re: /(Unable to (initialize|find) audio|audio sink|Steam Streaming Speakers|Couldn'?t (create|get) audio|AUDCLNT_E)/i,
    title: ['Audio device problem', '오디오 장치 문제'],
    fix: ['The audio output chosen for streaming is missing. Set Audio sink to empty (default device) in Streaming settings > Audio, or reinstall the Steam audio drivers.',
          '스트리밍용 오디오 출력 장치가 없습니다. 스트리밍 설정 > 오디오에서 오디오 싱크를 비우거나(기본 장치) Steam 오디오 드라이버를 다시 설치하세요.'],
  },
  {
    id: 'vigem', sev: 'warn',
    re: /(ViGEm|virtual (x360|xbox|ds4) (controller|gamepad)|Unable to create virtual)/i,
    title: ['Virtual gamepad driver missing', '가상 게임패드 드라이버 없음'],
    fix: ['Install ViGEmBus: run scripts\\install-gamepad.ps1 in the PlayNow Host folder as administrator, then restart the PC.',
          'ViGEmBus 를 설치하세요: PlayNow Host 폴더의 scripts\\install-gamepad.ps1 을 관리자 권한으로 실행한 뒤 PC 를 다시 시작하세요.'],
  },
  {
    id: 'prep', sev: 'warn',
    re: /(Couldn'?t run \[|\] failed with code|Couldn'?t spawn \[)/i,
    title: ['An app command failed', '앱 명령 실행 실패'],
    fix: ['A command in an app (or a before/after command) returned an error. Open Apps, check the path and quotes, and try it in a terminal.',
          '앱의 명령(또는 실행 전/후 명령)이 오류를 냈습니다. 앱 화면에서 경로와 따옴표를 확인하고 터미널에서 직접 실행해 보세요.'],
  },
  {
    id: 'pair', sev: 'warn', re: /(pair(ing)? (failed|error)|Invalid PIN|PIN.*(mismatch|incorrect))/i,
    title: ['Pairing failed', '페어링 실패'],
    fix: ['Re-enter the PIN while the device still shows it. If it keeps failing, unpair the device and pair again.', '기기에 PIN 이 표시된 동안 다시 입력하세요. 계속 실패하면 기기 페어링을 해제하고 다시 하세요.'],
  },
  {
    id: 'upnp', sev: 'info', re: /(UPnP|upnp).*(fail|error|not found|No valid IGD)/i,
    title: ['Router port forwarding (UPnP) unavailable', '공유기 포트 포워딩(UPnP) 불가'],
    fix: ['Only matters for streaming from outside your home. Enable UPnP on the router or forward the ports manually; turn UPnP off in Network settings to silence this.',
          '집 밖에서 스트리밍할 때만 필요합니다. 공유기에서 UPnP 를 켜거나 포트를 직접 열고, 필요 없으면 네트워크 설정에서 UPnP 를 끄세요.'],
  },
  {
    id: 'cert', sev: 'bad', re: /(certificate|private key|pkey|cert).*(fail|error|invalid|couldn'?t)/i,
    title: ['Host certificate problem', '호스트 인증서 문제'],
    fix: ['Delete config\\credentials (cacert.pem / cakey.pem) in the PlayNow Host folder and restart; devices will need to pair again.',
          'PlayNow Host 폴더의 config\\credentials (cacert.pem / cakey.pem) 를 지우고 다시 시작하세요. 기기는 다시 페어링해야 합니다.'],
  },
  {
    id: 'network', sev: 'warn', re: /(ping timeout|Connection (timed out|terminated)|Peer .* timed out|packet loss|lost connection)/i,
    title: ['A device connection dropped', '기기 연결이 끊김'],
    fix: ['Weak Wi-Fi or a busy network. Use 5 GHz / 6 GHz Wi-Fi or Ethernet for the PC, and lower the bitrate on the device.',
          'Wi-Fi 신호가 약하거나 네트워크가 바쁩니다. PC 는 유선이나 5/6 GHz Wi-Fi 를 쓰고, 기기에서 비트레이트를 낮춰 보세요.'],
  },
  {
    id: 'crash', sev: 'bad', re: /(Fatal:|terminate called|Exception|access violation|SIGSEGV)/i,
    title: ['The host hit a fatal error', '호스트에 치명적 오류 발생'],
    fix: ['The service restarts it automatically. If it repeats, update the GPU driver and send the log lines below with a bug report.',
          '서비스가 자동으로 다시 시작합니다. 반복되면 GPU 드라이버를 업데이트하고 아래 로그 줄을 첨부해 버그를 알려 주세요.'],
  },
];

/** Scan log text; returns [{rule, lines:[...], count, last}] newest first */
window.pnhExplainLog = function (text) {
  var lines = (text || '').split(/\r?\n/);
  var found = {};
  lines.forEach(function (line, idx) {
    if (!/(Error|Warning|Fatal)\s*:/.test(line) && !/error|fail/i.test(line)) return;
    for (var i = 0; i < window.PNH_EXPLAIN.length; i++) {
      var r = window.PNH_EXPLAIN[i];
      if (r.re.test(line)) {
        var f = found[r.id] || (found[r.id] = { rule: r, lines: [], count: 0, last: 0 });
        f.count++; f.last = idx;
        if (f.lines.length < 6) f.lines.push(line.trim());
        break;
      }
    }
  });
  return Object.keys(found).map(function (k) { return found[k]; }).sort(function (a, b) { return b.last - a.last; });
};
