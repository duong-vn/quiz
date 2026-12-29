(() => {
  'use strict';

  const $ = (id) => document.getElementById(id);

  const state = {
    ws: null,
    connected: false,
    reconnectDelay: 1000,
    reconnectTimer: null,
    pollTimer: null,
    timerInterval: null,
    manualLogout: false,
    view: 'auth',
    authMode: 'login',
    authBusy: false,
    createMode: 'create',
    user: null,
    pendingAuthUser: null,
    filter: 'ALL',
    rooms: [],
    pendingRooms: [],
    pendingScores: [],
    scoresTarget: null,
    waiting: null,
    exam: null,
    result: null,
    toastTimer: null
  };

  const dom = {
    connBadge: $('conn-badge'),
    connText: $('conn-text'),
    btnProtocol: $('btn-protocol'),
    protocolDrawer: $('protocol-drawer'),
    protocolLog: $('protocol-log'),
    btnClearLog: $('btn-clear-log'),
    userArea: $('user-area'),
    userName: $('user-name'),
    btnLogout: $('btn-logout'),
    toastBar: $('toast-bar'),

    views: {
      auth: $('view-auth'),
      lobby: $('view-lobby'),
      waiting: $('view-waiting'),
      exam: $('view-exam'),
      result: $('view-result')
    },

    tabLogin: $('tab-login'),
    tabRegister: $('tab-register'),
    authHeading: $('auth-heading'),
    authAlert: $('auth-alert'),
    authForm: $('auth-form'),
    authUser: $('auth-user'),
    authPass: $('auth-pass'),
    btnTogglePass: $('btn-toggle-pass'),
    authSubmit: $('auth-submit'),

    lobbySummary: $('lobby-summary'),
    btnRefreshRooms: $('btn-refresh-rooms'),
    filterBtns: Array.from(document.querySelectorAll('.chip[data-filter]')),
    roomsEmpty: $('rooms-empty'),
    roomsTableWrap: $('rooms-table-wrap'),
    roomsTbody: $('rooms-tbody'),

    modeCreate: $('mode-create'),
    modePractice: $('mode-practice'),
    createAlert: $('create-alert'),
    createForm: $('create-form'),
    cfgCount: $('cfg-count'),
    cfgSeconds: $('cfg-seconds'),
    createModeNote: $('create-mode-note'),
    createSubmit: $('create-submit'),
    presetBtns: Array.from(document.querySelectorAll('.preset-btn')),

    waitingHeading: $('waiting-heading'),
    waitingDesc: $('waiting-desc'),
    waitingCliCmd: $('waiting-cli-cmd'),
    waitingOwner: $('waiting-owner'),
    waitingCount: $('waiting-count'),
    waitingSeconds: $('waiting-seconds'),
    waitingSize: $('waiting-size'),
    waitingAlert: $('waiting-alert'),
    btnStartRoom: $('btn-start-room'),
    btnLeaveRoom: $('btn-leave-room'),

    examHeading: $('exam-heading'),
    examProgressText: $('exam-progress-text'),
    examTimer: $('exam-timer'),
    examTimerVal: $('exam-timer-val'),
    btnOpenSubmit: $('btn-open-submit'),
    examBanner: $('exam-banner'),
    qIndexLabel: $('q-index-label'),
    qSyncLabel: $('q-sync-label'),
    qStem: $('q-stem'),
    qOptions: $('q-options'),
    btnPrevQ: $('btn-prev-q'),
    btnNextQ: $('btn-next-q'),
    navAnsweredCount: $('nav-answered-count'),
    qPalette: $('q-palette'),

    resultSubtitle: $('result-subtitle'),
    resultScore: $('result-score'),
    resultPercent: $('result-percent'),
    resultBoardSection: $('result-board-section'),
    resultScoresTbody: $('result-scores-tbody'),
    btnBackLobby: $('btn-back-lobby'),

    dialogSubmit: $('dialog-submit'),
    dialogSubmitBody: $('dialog-submit-body'),
    dialogScores: $('dialog-scores'),
    dialogScoresTitle: $('dialog-scores-title'),
    dialogScoresMeta: $('dialog-scores-meta'),
    dialogScoresEmpty: $('dialog-scores-empty'),
    dialogScoresWrap: $('dialog-scores-wrap'),
    dialogScoresTbody: $('dialog-scores-tbody')
  };

  /* Fallback for <dialog closedby="any"> on browsers without native support. */
  function installDialogLightDismissFallback() {
    if ('closedBy' in HTMLDialogElement.prototype) return;
    const outside = (e, dialog) => {
      const r = dialog.getBoundingClientRect();
      return e.clientX < r.left || e.clientX > r.right || e.clientY < r.top || e.clientY > r.bottom;
    };
    for (const dialog of document.querySelectorAll('dialog[closedby="any"]')) {
      let pressedOutside = false;
      dialog.addEventListener('pointerdown', (e) => {
        pressedOutside = outside(e, dialog);
      });
      dialog.addEventListener('pointerup', (e) => {
        if (pressedOutside && outside(e, dialog)) dialog.close();
      });
    }
  }

  function timeStamp() {
    const d = new Date();
    return d.toTimeString().slice(0, 8);
  }

  function logProtocol(dir, text) {
    let display = text;
    if (dir === 'TX' && (text.startsWith('LOGIN ') || text.startsWith('REGISTER '))) {
      const parts = text.split(' ');
      if (parts.length >= 3) display = `${parts[0]} ${parts[1]} ••••••••`;
    }
    const row = document.createElement('div');
    row.className = 'log-entry';
    const ts = document.createElement('span');
    ts.className = 'log-time';
    ts.textContent = timeStamp();
    const tag = document.createElement('span');
    tag.className = dir === 'TX' ? 'log-dir-tx' : dir === 'RX' ? 'log-dir-rx' : 'log-dir-sys';
    tag.textContent = dir === 'TX' ? '→' : dir === 'RX' ? '←' : '•';
    const body = document.createElement('span');
    body.textContent = display;
    row.append(ts, tag, body);
    dom.protocolLog.appendChild(row);
    while (dom.protocolLog.childElementCount > 200) {
      dom.protocolLog.removeChild(dom.protocolLog.firstChild);
    }
    dom.protocolLog.scrollTop = dom.protocolLog.scrollHeight;
  }

  function showToast(message, kind = 'info', duration = 4500) {
    clearTimeout(state.toastTimer);
    dom.toastBar.textContent = message;
    dom.toastBar.className = 'toast-bar' + (kind === 'error' ? ' toast-error' : kind === 'success' ? ' toast-success' : '');
    dom.toastBar.hidden = false;
    if (duration > 0) {
      state.toastTimer = setTimeout(() => {
        dom.toastBar.hidden = true;
      }, duration);
    }
  }

  function setAlert(el, message, kind = 'error') {
    if (!message) {
      el.hidden = true;
      el.textContent = '';
      return;
    }
    el.textContent = message;
    el.className = 'alert' + (kind === 'info' ? ' alert-info' : kind === 'success' ? ' alert-success' : '');
    el.hidden = false;
  }

  function setConnStatus(kind, text) {
    dom.connBadge.className = `status-pill status-${kind}`;
    dom.connText.textContent = text;
  }

  function switchView(next) {
    state.view = next;
    for (const [name, el] of Object.entries(dom.views)) {
      el.hidden = name !== next;
    }
    if (next !== 'exam') stopExamTimer();
    updateAutoPoll();
  }

  function updateAutoPoll() {
    clearInterval(state.pollTimer);
    state.pollTimer = null;
    if (!state.connected || !state.user) return;
    if (state.view === 'lobby') {
      state.pollTimer = setInterval(() => sendCommand('LIST', true), 4000);
    } else if (state.view === 'waiting') {
      state.pollTimer = setInterval(() => sendCommand('LIST', true), 2500);
    }
  }

  function sendCommand(line, quiet = false) {
    if (!state.ws || state.ws.readyState !== WebSocket.OPEN) {
      if (!quiet) showToast('Chưa kết nối tới máy chủ. Vui lòng đợi kết nối lại.', 'error');
      return false;
    }
    state.ws.send(line);
    if (!quiet) logProtocol('TX', line);
    return true;
  }

  function connect() {
    clearTimeout(state.reconnectTimer);
    if (state.ws && (state.ws.readyState === WebSocket.CONNECTING || state.ws.readyState === WebSocket.OPEN)) {
      return;
    }
    const proto = location.protocol === 'https:' ? 'wss://' : 'ws://';
    const url = `${proto}${location.host}/ws`;
    setConnStatus('connecting', 'Đang kết nối...');

    const ws = new WebSocket(url);
    state.ws = ws;

    ws.addEventListener('open', () => {
      state.connected = true;
      state.reconnectDelay = 1000;
      setConnStatus('online', 'Đã kết nối');
      logProtocol('SYS', `Kết nối WebSocket tới ${url}`);
    });

    ws.addEventListener('message', (event) => {
      const text = typeof event.data === 'string' ? event.data : '';
      for (const line of text.split('\n')) {
        if (line.length > 0) handleServerLine(line);
      }
    });

    ws.addEventListener('close', () => {
      const wasLoggedIn = Boolean(state.user);
      const wasManual = state.manualLogout;
      state.connected = false;
      state.ws = null;
      state.authBusy = false;
      dom.authSubmit.disabled = false;
      clearInterval(state.pollTimer);
      stopExamTimer();

      state.user = null;
      state.waiting = null;
      state.exam = null;
      dom.userArea.hidden = true;
      if (dom.dialogSubmit.open) dom.dialogSubmit.close();
      if (dom.dialogScores.open) dom.dialogScores.close();

      if (wasManual) {
        state.manualLogout = false;
        logProtocol('SYS', 'Đã đăng xuất khỏi máy chủ');
        switchView('auth');
        setAlert(dom.authAlert, 'Bạn đã đăng xuất thành công.', 'info');
      } else {
        logProtocol('SYS', 'Mất kết nối tới máy chủ');
        setConnStatus('offline', 'Mất kết nối — đang thử lại...');
        switchView('auth');
        if (wasLoggedIn) {
          setAlert(
            dom.authAlert,
            'Kết nối tới máy chủ bị gián đoạn. Đăng nhập lại bằng cùng tài khoản để tiếp tục nếu phòng thi vẫn đang mở.',
            'error'
          );
        }
      }

      const delay = wasManual ? 300 : state.reconnectDelay;
      if (!wasManual) state.reconnectDelay = Math.min(state.reconnectDelay * 2, 5000);
      state.reconnectTimer = setTimeout(connect, delay);
    });
  }

  function translateError(line) {
    const rest = line.slice(4).trim();
    const [code, ...more] = rest.split(' ');
    const detail = more.join(' ');
    switch (code) {
      case 'FORMAT':
        return 'Sai định dạng: tên tài khoản 1–32 ký tự chữ/số/_, mật khẩu 8–72 ký tự không khoảng trắng.';
      case 'NAME_TAKEN':
        return 'Tên tài khoản này đã tồn tại. Hãy chọn tên khác hoặc chuyển sang Đăng nhập.';
      case 'LOGIN':
        return 'Tên tài khoản hoặc mật khẩu không đúng.';
      case 'ALREADY_ONLINE':
        return 'Tài khoản này đang đăng nhập ở một phiên khác (terminal hoặc tab trình duyệt khác).';
      case 'ALREADY_LOGGED_IN':
        return 'Phiên hiện tại đã đăng nhập.';
      case 'AUTH_BUSY':
        return 'Máy chủ đang xử lý nhiều yêu cầu xác thực cùng lúc. Vui lòng thử lại sau vài giây.';
      case 'AUTH_WORKER':
      case 'REGISTER':
      case 'STORAGE':
        return 'Máy chủ gặp lỗi lưu trữ hoặc xác thực tạm thời. Vui lòng thử lại.';
      case 'LOGIN_REQUIRED':
        return 'Vui lòng đăng nhập trước khi thực hiện thao tác này.';
      case 'ALREADY_IN_ROOM':
        return 'Bạn đang ở trong một phòng khác nên không thể tạo hoặc vào phòng mới.';
      case 'CAPACITY':
        return 'Máy chủ đã đạt giới hạn số phòng hoạt động đồng thời (64 phòng).';
      case 'CANNOT_JOIN':
        return 'Không thể vào phòng này (phòng đã bắt đầu, đã đầy hoặc đã bị hủy).';
      case 'NOT_EDITABLE':
        return 'Không thể sửa hoặc nộp bài lúc này (đã hết giờ, đã nộp hoặc bạn không phải chủ phòng).';
      case 'NO_FINISHED_ROOM':
        return 'Phòng này chưa kết thúc hoặc không tồn tại bảng điểm.';
      case 'LIMIT': {
        const m = detail.match(/questions=1\.\.(\d+)/);
        if (m) {
          dom.cfgCount.max = m[1];
          return `Số câu hỏi phải từ 1 đến ${m[1]} (theo ngân hàng câu hỏi hiện có) và thời gian từ 1 đến 7200 giây.`;
        }
        return `Vượt giới hạn cho phép (${detail}).`;
      }
      case 'BAD_LINE':
      case 'BAD_COMMAND':
      case 'NOT_IN_ROOM_OR_BAD_COMMAND':
        return `Yêu cầu không hợp lệ hoặc trạng thái phòng đã thay đổi (${code}).`;
      default:
        return `Máy chủ báo lỗi: ${rest}`;
    }
  }

  function parseQuestionLine(line) {
    const m = line.match(/^QUESTION (\d+) ([\s\S]*)$/);
    if (!m) return null;
    const index = Number(m[1]);
    const body = m[2];
    const parts = body.match(/^([\s\S]*?) \| A: ([\s\S]*?) \| B: ([\s\S]*?) \| C: ([\s\S]*?) \| D: ([\s\S]*)$/);
    if (parts) {
      return {
        index,
        stem: parts[1],
        options: { A: parts[2], B: parts[3], C: parts[4], D: parts[5] }
      };
    }
    return {
      index,
      stem: body,
      options: { A: 'Đáp án A', B: 'Đáp án B', C: 'Đáp án C', D: 'Đáp án D' }
    };
  }

  function handleServerLine(line) {
    if (!line.startsWith('ROOM ') && line !== 'OK LIST') {
      logProtocol('RX', line);
    }

    if (line.startsWith('ROOM ')) {
      const p = line.split(' ');
      if (p.length >= 7) {
        state.pendingRooms.push({
          id: Number(p[1]),
          status: p[2],
          owner: p[3],
          count: Number(p[4]),
          seconds: Number(p[5]),
          size: Number(p[6])
        });
      }
      return;
    }

    if (line === 'OK LIST') {
      state.rooms = state.pendingRooms;
      state.pendingRooms = [];
      renderRooms();
      syncWaitingFromRooms();
      return;
    }

    if (line.startsWith('SCORE ')) {
      const p = line.split(' ');
      if (p.length >= 4) {
        state.pendingScores.push({
          name: p[1],
          correct: Number(p[2]),
          total: Number(p[3])
        });
      }
      return;
    }

    if (line === 'OK RESULTS') {
      const scores = state.pendingScores;
      state.pendingScores = [];
      renderScores(scores);
      return;
    }

    if (line === 'OK REGISTER') {
      state.authBusy = false;
      dom.authSubmit.disabled = false;
      setAuthMode('login');
      dom.authPass.value = '';
      setAlert(dom.authAlert, 'Đăng ký tài khoản thành công! Nhập lại mật khẩu để đăng nhập.', 'success');
      dom.authPass.focus();
      return;
    }

    if (line === 'OK LOGIN') {
      state.authBusy = false;
      dom.authSubmit.disabled = false;
      state.user = state.pendingAuthUser;
      state.pendingAuthUser = null;
      dom.authPass.value = '';
      setAlert(dom.authAlert, '');
      dom.userName.textContent = state.user;
      dom.userArea.hidden = false;
      switchView('lobby');
      sendCommand('LIST');
      return;
    }

    if (line === 'OK QUIT') {
      state.manualLogout = true;
      return;
    }

    if (line.startsWith('EVENT RESUME ')) {
      const p = line.split(' ');
      const roomId = Number(p[2]);
      const phase = p[3];
      if (phase === 'WAITING') {
        state.waiting = {
          id: roomId,
          owner: '...',
          isOwner: false,
          count: null,
          seconds: null,
          size: null
        };
        renderWaiting();
        switchView('waiting');
        showToast(`Đã khôi phục phiên ở phòng chờ #${roomId}.`, 'info');
        sendCommand('LIST');
      } else if (phase === 'RUNNING') {
        state.exam = {
          practice: roomId === 0,
          roomId,
          count: 0,
          questions: [],
          answers: {},
          confirmed: {},
          current: 1,
          submitted: false,
          resumed: true,
          deadlineMs: performance.now()
        };
        showToast(
          roomId === 0
            ? 'Đã khôi phục bài luyện tập đang làm.'
            : `Đã khôi phục bài thi phòng #${roomId}.`,
          'info'
        );
      } else if (phase === 'SUBMITTED') {
        state.exam = {
          practice: roomId === 0,
          roomId,
          count: 0,
          questions: [],
          answers: {},
          confirmed: {},
          current: 1,
          submitted: true,
          resumed: true,
          deadlineMs: null
        };
        renderSubmittedOnly();
        switchView('exam');
        sendCommand('LIST');
      }
      return;
    }

    if (line.startsWith('OK CREATE ')) {
      const id = Number(line.split(' ')[2]);
      setAlert(dom.createAlert, '');
      state.waiting = {
        id,
        owner: state.user,
        isOwner: true,
        count: Number(dom.cfgCount.value),
        seconds: Number(dom.cfgSeconds.value),
        size: 1
      };
      renderWaiting();
      switchView('waiting');
      sendCommand('LIST', true);
      return;
    }

    if (line.startsWith('OK PRACTICE ')) {
      setAlert(dom.createAlert, '');
      state.exam = {
        practice: true,
        roomId: 0,
        count: Number(dom.cfgCount.value),
        questions: [],
        answers: {},
        confirmed: {},
        current: 1,
        submitted: false,
        resumed: false,
        deadlineMs: performance.now()
      };
      return;
    }

    if (line.startsWith('OK JOIN ')) {
      const id = Number(line.split(' ')[2]);
      const found = state.rooms.find((r) => r.id === id);
      state.waiting = {
        id,
        owner: found ? found.owner : '...',
        isOwner: found ? found.owner === state.user : false,
        count: found ? found.count : null,
        seconds: found ? found.seconds : null,
        size: found ? found.size + 1 : null
      };
      renderWaiting();
      switchView('waiting');
      sendCommand('LIST', true);
      return;
    }

    if (line === 'OK LEAVE') {
      const wasOwner = state.waiting && state.waiting.isOwner;
      const rid = state.waiting ? state.waiting.id : '';
      state.waiting = null;
      switchView('lobby');
      showToast(wasOwner ? `Đã hủy phòng #${rid}.` : `Đã rời phòng #${rid}.`, 'info');
      sendCommand('LIST');
      return;
    }

    if (line.startsWith('EVENT CANCELLED ')) {
      const rid = line.split(' ')[2];
      state.waiting = null;
      switchView('lobby');
      showToast(`Chủ phòng đã hủy phòng #${rid}.`, 'error', 6000);
      sendCommand('LIST');
      return;
    }

    if (line === 'OK START') {
      return;
    }

    if (line.startsWith('EVENT BEGIN ')) {
      const p = line.split(' ');
      const count = Number(p[2]);
      const secondsLeft = Number(p[3]);
      const existing = state.exam;
      const fromWaiting = state.waiting;
      state.waiting = null;
      state.exam = {
        practice: existing ? existing.practice : !fromWaiting,
        roomId: existing ? existing.roomId : fromWaiting ? fromWaiting.id : 0,
        count,
        questions: [],
        answers: {},
        confirmed: {},
        current: 1,
        submitted: false,
        resumed: Boolean(existing && existing.resumed),
        deadlineMs: performance.now() + secondsLeft * 1000
      };
      renderExamShell();
      switchView('exam');
      startExamTimer();
      return;
    }

    if (line.startsWith('QUESTION ')) {
      if (!state.exam) return;
      const q = parseQuestionLine(line);
      if (!q) return;
      state.exam.questions[q.index - 1] = q;
      if (q.index === state.exam.current) renderCurrentQuestion();
      renderPalette();
      updateExamProgress();
      return;
    }

    if (line.startsWith('OK ANSWER ')) {
      const qIdx = Number(line.split(' ')[2]);
      if (state.exam && state.exam.answers[qIdx]) {
        state.exam.confirmed[qIdx] = state.exam.answers[qIdx];
        if (state.exam.current === qIdx) updateSyncLabel();
        renderPalette();
      }
      return;
    }

    if (line === 'OK SUBMIT') {
      if (state.exam) {
        state.exam.submitted = true;
        renderExamShell();
        renderCurrentQuestion();
      }
      return;
    }

    if (line.startsWith('RESULT ')) {
      const p = line.split(' ');
      const correct = Number(p[1]);
      const total = Number(p[2]);
      const roomId = state.exam ? state.exam.roomId : 0;
      const practice = state.exam ? state.exam.practice : roomId === 0;
      if (dom.dialogSubmit.open) dom.dialogSubmit.close();
      state.exam = null;
      state.result = { correct, total, roomId, practice };
      renderResult();
      switchView('result');
      if (!practice && roomId > 0) {
        state.scoresTarget = { mode: 'result', roomId };
        sendCommand(`RESULTS ${roomId}`);
      }
      return;
    }

    if (line.startsWith('ERR ')) {
      const msg = translateError(line);
      if (state.authBusy || state.view === 'auth') {
        state.authBusy = false;
        dom.authSubmit.disabled = false;
        setAlert(dom.authAlert, msg, 'error');
      } else if (state.view === 'lobby') {
        if (line.startsWith('ERR LIMIT') || line.startsWith('ERR ALREADY_IN_ROOM') || line.startsWith('ERR CAPACITY')) {
          setAlert(dom.createAlert, msg, 'error');
        } else {
          showToast(msg, 'error');
        }
      } else if (state.view === 'waiting') {
        setAlert(dom.waitingAlert, msg, 'error');
      } else {
        showToast(msg, 'error');
      }
    }
  }

  /* ---- AUTH UI ---- */
  function setAuthMode(mode) {
    state.authMode = mode;
    const isLogin = mode === 'login';
    dom.tabLogin.setAttribute('aria-pressed', String(isLogin));
    dom.tabRegister.setAttribute('aria-pressed', String(!isLogin));
    dom.authHeading.textContent = isLogin ? 'Đăng nhập phòng thi' : 'Tạo tài khoản mới';
    dom.authSubmit.textContent = isLogin ? 'Đăng nhập' : 'Đăng ký tài khoản';
    dom.authPass.autocomplete = isLogin ? 'current-password' : 'new-password';
    setAlert(dom.authAlert, '');
  }

  function validateAuthInputs() {
    const user = dom.authUser.value.trim();
    const pass = dom.authPass.value;
    dom.authUser.setAttribute('aria-invalid', 'false');
    dom.authPass.setAttribute('aria-invalid', 'false');

    if (!/^[A-Za-z0-9_]{1,32}$/.test(user)) {
      dom.authUser.setAttribute('aria-invalid', 'true');
      setAlert(dom.authAlert, 'Tên tài khoản phải dài 1–32 ký tự và chỉ gồm chữ cái không dấu, số hoặc dấu gạch dưới (_).');
      dom.authUser.focus();
      return null;
    }
    if (pass.length < 8 || pass.length > 72 || !/^[\x21-\x7e]+$/.test(pass)) {
      dom.authPass.setAttribute('aria-invalid', 'true');
      setAlert(dom.authAlert, 'Mật khẩu phải dài 8–72 ký tự ASCII in được và không chứa khoảng trắng.');
      dom.authPass.focus();
      return null;
    }
    return { user, pass };
  }

  /* ---- LOBBY UI ---- */
  function formatDuration(sec) {
    if (sec == null) return '—';
    if (sec < 60) return `${sec} giây`;
    const m = Math.floor(sec / 60);
    const s = sec % 60;
    return s ? `${m}p ${s}s` : `${m} phút`;
  }

  function renderRooms() {
    const total = state.rooms.length;
    const waitingCount = state.rooms.filter((r) => r.status === 'WAITING').length;
    const runningCount = state.rooms.filter((r) => r.status === 'RUNNING').length;
    dom.lobbySummary.textContent =
      total === 0
        ? 'Chưa có phòng công khai nào trên máy chủ.'
        : `${total} phòng (${waitingCount} đang chờ · ${runningCount} đang thi)`;

    const order = { WAITING: 0, RUNNING: 1, FINISHED: 2 };
    const filtered = state.rooms
      .filter((r) => state.filter === 'ALL' || r.status === state.filter)
      .slice()
      .sort((a, b) => order[a.status] - order[b.status] || b.id - a.id);

    dom.roomsEmpty.hidden = filtered.length > 0;
    dom.roomsTableWrap.hidden = filtered.length === 0;
    dom.roomsTbody.textContent = '';

    for (const room of filtered) {
      const tr = document.createElement('tr');

      const th = document.createElement('th');
      th.className = 'num';
      th.textContent = `#${room.id}`;

      const tdStatus = document.createElement('td');
      tdStatus.dataset.label = 'Trạng thái';
      const badge = document.createElement('span');
      badge.className =
        'badge ' +
        (room.status === 'WAITING'
          ? 'badge-waiting'
          : room.status === 'RUNNING'
            ? 'badge-running'
            : 'badge-finished');
      badge.textContent =
        room.status === 'WAITING' ? 'Đang chờ' : room.status === 'RUNNING' ? 'Đang thi' : 'Đã kết thúc';
      tdStatus.appendChild(badge);

      const tdOwner = document.createElement('td');
      tdOwner.dataset.label = 'Chủ phòng';
      tdOwner.textContent = room.owner === state.user ? `${room.owner} (bạn)` : room.owner;

      const tdSpec = document.createElement('td');
      tdSpec.dataset.label = 'Đề thi';
      tdSpec.className = 'num';
      tdSpec.textContent = `${room.count} câu · ${formatDuration(room.seconds)}`;

      const tdSize = document.createElement('td');
      tdSize.dataset.label = 'Thí sinh';
      tdSize.className = 'num';
      tdSize.textContent = `${room.size} / 32`;

      const tdAction = document.createElement('td');
      tdAction.className = 'col-action';
      if (room.status === 'WAITING') {
        const btn = document.createElement('button');
        btn.type = 'button';
        btn.className = 'btn btn-primary btn-sm';
        btn.textContent = 'Vào phòng';
        btn.addEventListener('click', () => sendCommand(`JOIN ${room.id}`));
        tdAction.appendChild(btn);
      } else if (room.status === 'FINISHED') {
        const btn = document.createElement('button');
        btn.type = 'button';
        btn.className = 'btn btn-outline btn-sm';
        btn.textContent = 'Xem điểm';
        btn.addEventListener('click', () => {
          state.scoresTarget = { mode: 'dialog', room };
          sendCommand(`RESULTS ${room.id}`);
        });
        tdAction.appendChild(btn);
      } else {
        const span = document.createElement('span');
        span.className = 'muted';
        span.textContent = 'Đã khóa';
        tdAction.appendChild(span);
      }

      tr.append(th, tdStatus, tdOwner, tdSpec, tdSize, tdAction);
      dom.roomsTbody.appendChild(tr);
    }
  }

  function setCreateMode(mode) {
    state.createMode = mode;
    const isCreate = mode === 'create';
    dom.modeCreate.setAttribute('aria-pressed', String(isCreate));
    dom.modePractice.setAttribute('aria-pressed', String(!isCreate));
    dom.createSubmit.textContent = isCreate ? 'Tạo phòng thi' : 'Bắt đầu luyện tập';
    dom.createModeNote.textContent = isCreate
      ? 'Phòng công khai hiển thị trong danh sách. Chủ phòng cũng dự thi và nhấn bắt đầu khi đủ người.'
      : 'Bài luyện tập cá nhân bắt đầu ngay lập tức và trả điểm ngay khi nộp bài (không lưu vào bảng điểm công khai).';
    setAlert(dom.createAlert, '');
  }

  /* ---- WAITING ROOM UI ---- */
  function syncWaitingFromRooms() {
    if (!state.waiting) return;
    const match = state.rooms.find((r) => r.id === state.waiting.id);
    if (!match) return;
    state.waiting.owner = match.owner;
    state.waiting.isOwner = match.owner === state.user;
    state.waiting.count = match.count;
    state.waiting.seconds = match.seconds;
    state.waiting.size = match.size;
    renderWaiting();
  }

  function renderWaiting() {
    const w = state.waiting;
    if (!w) return;
    setAlert(dom.waitingAlert, '');
    dom.waitingHeading.textContent = `Phòng thi #${w.id}`;
    dom.waitingCliCmd.textContent = `JOIN ${w.id}`;
    dom.waitingOwner.textContent = w.owner === state.user ? `${w.owner} (bạn)` : w.owner;
    dom.waitingCount.textContent = w.count != null ? `${w.count} câu` : '—';
    dom.waitingSeconds.textContent = w.seconds != null ? formatDuration(w.seconds) : '—';
    dom.waitingSize.textContent = w.size != null ? `${w.size} / 32 người` : 'Đang cập nhật...';

    if (w.isOwner) {
      dom.waitingDesc.textContent =
        'Bạn là chủ phòng. Chia sẻ mã phòng cho thí sinh (web hoặc terminal) rồi bấm Bắt đầu phát đề khi sẵn sàng.';
      dom.btnStartRoom.hidden = false;
      dom.btnLeaveRoom.textContent = 'Hủy phòng thi';
    } else {
      dom.waitingDesc.textContent =
        'Đang chờ chủ phòng phát đề. Đề thi và đồng hồ đếm ngược sẽ tự động mở khi phòng bắt đầu.';
      dom.btnStartRoom.hidden = true;
      dom.btnLeaveRoom.textContent = 'Rời phòng';
    }
  }

  /* ---- EXAM UI ---- */
  function formatClock(totalSeconds) {
    const s = Math.max(0, Math.ceil(totalSeconds));
    const hrs = Math.floor(s / 3600);
    const mins = Math.floor((s % 3600) / 60);
    const secs = s % 60;
    const pad = (n) => String(n).padStart(2, '0');
    return hrs > 0 ? `${pad(hrs)}:${pad(mins)}:${pad(secs)}` : `${pad(mins)}:${pad(secs)}`;
  }

  function stopExamTimer() {
    clearInterval(state.timerInterval);
    state.timerInterval = null;
  }

  function startExamTimer() {
    stopExamTimer();
    const tick = () => {
      if (!state.exam || state.exam.deadlineMs == null) {
        dom.examTimerVal.textContent = '--:--';
        return;
      }
      const leftSec = Math.max(0, (state.exam.deadlineMs - performance.now()) / 1000);
      dom.examTimerVal.textContent = formatClock(leftSec);
      dom.examTimer.className =
        'timer-pill num' +
        (leftSec <= 10 ? ' timer-danger' : leftSec <= 30 ? ' timer-warn' : '');
    };
    tick();
    state.timerInterval = setInterval(tick, 250);
  }

  function updateExamProgress() {
    if (!state.exam) return;
    const answered = Object.keys(state.exam.answers).length;
    const total = state.exam.count;
    dom.examProgressText.textContent = `Đã trả lời ${answered} / ${total} câu`;
    dom.navAnsweredCount.textContent = `${answered}/${total}`;
  }

  function updateSyncLabel() {
    if (!state.exam) return;
    const qIdx = state.exam.current;
    const picked = state.exam.answers[qIdx];
    const saved = state.exam.confirmed[qIdx];
    if (!picked) {
      dom.qSyncLabel.textContent = state.exam.resumed
        ? 'Chưa chọn lại trong phiên này'
        : 'Chưa chọn đáp án';
      dom.qSyncLabel.className = 'sync-label';
    } else if (saved === picked) {
      dom.qSyncLabel.textContent = `Đã lưu đáp án ${saved} trên máy chủ`;
      dom.qSyncLabel.className = 'sync-label synced';
    } else {
      dom.qSyncLabel.textContent = `Đang gửi đáp án ${picked}...`;
      dom.qSyncLabel.className = 'sync-label';
    }
  }

  function renderExamShell() {
    const ex = state.exam;
    if (!ex) return;
    dom.examHeading.textContent = ex.practice ? 'Luyện tập cá nhân' : `Phòng thi #${ex.roomId}`;
    dom.btnOpenSubmit.disabled = ex.submitted;
    dom.btnOpenSubmit.textContent = ex.submitted ? 'Đã nộp bài' : 'Nộp bài';

    if (ex.submitted) {
      setAlert(
        dom.examBanner,
        ex.practice
          ? 'Đã nộp bài. Đang nhận kết quả từ máy chủ...'
          : 'Bài làm của bạn đã được ghi nhận trên máy chủ. Điểm sẽ được công bố đồng loạt khi hết thời gian phòng thi.',
        'success'
      );
    } else if (ex.resumed) {
      setAlert(
        dom.examBanner,
        'Phiên thi đã được khôi phục. Các đáp án bạn đã gửi trước khi mất kết nối vẫn được giữ nguyên trên máy chủ — chọn lại nếu muốn thay đổi.',
        'info'
      );
    } else {
      setAlert(dom.examBanner, '');
    }
    updateExamProgress();
  }

  function renderSubmittedOnly() {
    renderExamShell();
    dom.examTimerVal.textContent = 'Đã nộp';
    dom.examTimer.className = 'timer-pill num';
    dom.qIndexLabel.textContent = 'Đã nộp bài';
    dom.qSyncLabel.textContent = 'Đang chờ hết giờ';
    dom.qStem.textContent =
      'Bạn đã nộp bài cho phòng thi này trước đó. Hãy giữ trang này mở để nhận điểm ngay khi đồng hồ của máy chủ kết thúc.';
    dom.qOptions.textContent = '';
    dom.qPalette.textContent = '';
    dom.btnPrevQ.disabled = true;
    dom.btnNextQ.disabled = true;
  }

  function selectAnswer(qIdx, letter) {
    if (!state.exam || state.exam.submitted) return;
    state.exam.answers[qIdx] = letter;
    updateSyncLabel();
    updateExamProgress();
    renderPalette();
    sendCommand(`ANSWER ${qIdx} ${letter}`);
  }

  function renderCurrentQuestion() {
    const ex = state.exam;
    if (!ex) return;
    const q = ex.questions[ex.current - 1];
    dom.qIndexLabel.textContent = `Câu ${ex.current} / ${ex.count}`;
    dom.btnPrevQ.disabled = ex.current <= 1;
    dom.btnNextQ.disabled = ex.current >= ex.count;
    updateSyncLabel();

    if (!q) {
      dom.qStem.textContent = 'Đang tải nội dung câu hỏi từ máy chủ...';
      dom.qOptions.textContent = '';
      return;
    }

    dom.qStem.textContent = q.stem;
    dom.qOptions.textContent = '';
    const picked = ex.answers[q.index] || '';

    for (const letter of ['A', 'B', 'C', 'D']) {
      const wrap = document.createElement('div');
      wrap.className = 'option-item';

      const inputId = `q-${q.index}-opt-${letter}`;
      const input = document.createElement('input');
      input.type = 'radio';
      input.className = 'option-input';
      input.name = `question-${q.index}`;
      input.id = inputId;
      input.value = letter;
      input.checked = picked === letter;
      input.disabled = ex.submitted;
      input.addEventListener('change', () => {
        if (input.checked) selectAnswer(q.index, letter);
      });

      const label = document.createElement('label');
      label.className = 'option-label';
      label.htmlFor = inputId;

      const keyBadge = document.createElement('span');
      keyBadge.className = 'option-key';
      keyBadge.textContent = letter;

      const textSpan = document.createElement('span');
      textSpan.className = 'option-text';
      textSpan.textContent = q.options[letter];

      label.append(keyBadge, textSpan);
      wrap.append(input, label);
      dom.qOptions.appendChild(wrap);
    }
  }

  function renderPalette() {
    const ex = state.exam;
    if (!ex) return;
    dom.qPalette.textContent = '';
    for (let i = 1; i <= ex.count; i++) {
      const btn = document.createElement('button');
      btn.type = 'button';
      const ans = ex.answers[i] || '';
      btn.className =
        'q-tile num' +
        (i === ex.current ? ' is-current' : '') +
        (ans ? ' is-answered' : '');
      btn.setAttribute('aria-label', ans ? `Câu ${i}, đã chọn ${ans}` : `Câu ${i}, chưa trả lời`);
      if (i === ex.current) btn.setAttribute('aria-current', 'step');

      const numSpan = document.createElement('span');
      numSpan.textContent = String(i);
      const ansSpan = document.createElement('span');
      ansSpan.className = 'q-tile-ans';
      ansSpan.textContent = ans || '—';
      btn.append(numSpan, ansSpan);

      btn.addEventListener('click', () => {
        ex.current = i;
        renderCurrentQuestion();
        renderPalette();
      });
      dom.qPalette.appendChild(btn);
    }
  }

  /* ---- RESULTS & SCOREBOARD UI ---- */
  function fillScoreTable(tbody, scores) {
    tbody.textContent = '';
    const sorted = scores.slice().sort((a, b) => b.correct - a.correct);
    let rank = 1;
    sorted.forEach((entry, idx) => {
      if (idx > 0 && entry.correct < sorted[idx - 1].correct) rank = idx + 1;
      const tr = document.createElement('tr');
      if (entry.name === state.user) tr.className = 'row-self';

      const thRank = document.createElement('th');
      thRank.className = 'num';
      thRank.textContent = `#${rank}`;

      const tdName = document.createElement('td');
      tdName.textContent = entry.name === state.user ? `${entry.name} (bạn)` : entry.name;

      const tdScore = document.createElement('td');
      tdScore.className = 'num';
      tdScore.textContent = `${entry.correct} / ${entry.total}`;

      const tdPct = document.createElement('td');
      tdPct.className = 'num';
      const pct = entry.total > 0 ? Math.round((entry.correct / entry.total) * 100) : 0;
      tdPct.textContent = `${pct}%`;

      tr.append(thRank, tdName, tdScore, tdPct);
      tbody.appendChild(tr);
    });
  }

  function renderResult() {
    const r = state.result;
    if (!r) return;
    const pct = r.total > 0 ? Math.round((r.correct / r.total) * 100) : 0;
    dom.resultSubtitle.textContent = r.practice
      ? 'Bài luyện tập cá nhân đã hoàn thành.'
      : `Phòng thi #${r.roomId} đã kết thúc và lưu điểm vào cơ sở dữ liệu.`;
    dom.resultScore.textContent = `${r.correct} / ${r.total}`;
    dom.resultPercent.textContent = `${pct}%`;
    dom.resultBoardSection.hidden = r.practice;
    if (!r.practice) dom.resultScoresTbody.textContent = '';
  }

  function renderScores(scores) {
    const target = state.scoresTarget;
    state.scoresTarget = null;
    if (!target) return;

    if (target.mode === 'result') {
      dom.resultBoardSection.hidden = false;
      fillScoreTable(dom.resultScoresTbody, scores);
      return;
    }

    const room = target.room;
    dom.dialogScoresTitle.textContent = `Bảng điểm phòng #${room.id}`;
    dom.dialogScoresMeta.textContent = `Chủ phòng: ${room.owner} · ${room.count} câu · ${formatDuration(room.seconds)} · ${room.size} thí sinh`;
    dom.dialogScoresEmpty.hidden = scores.length > 0;
    dom.dialogScoresWrap.hidden = scores.length === 0;
    fillScoreTable(dom.dialogScoresTbody, scores);
    dom.dialogScores.showModal();
  }

  /* ---- EVENT LISTENERS ---- */
  dom.btnProtocol.addEventListener('click', () => {
    const nextOpen = dom.protocolDrawer.hidden;
    dom.protocolDrawer.hidden = !nextOpen;
    dom.btnProtocol.setAttribute('aria-expanded', String(nextOpen));
  });

  dom.btnClearLog.addEventListener('click', () => {
    dom.protocolLog.textContent = '';
  });

  dom.btnLogout.addEventListener('click', () => {
    state.manualLogout = true;
    sendCommand('QUIT');
  });

  dom.tabLogin.addEventListener('click', () => setAuthMode('login'));
  dom.tabRegister.addEventListener('click', () => setAuthMode('register'));

  dom.btnTogglePass.addEventListener('click', () => {
    const showing = dom.authPass.type === 'text';
    dom.authPass.type = showing ? 'password' : 'text';
    dom.btnTogglePass.setAttribute('aria-pressed', String(!showing));
    dom.btnTogglePass.setAttribute('aria-label', showing ? 'Hiện mật khẩu' : 'Ẩn mật khẩu');
    dom.btnTogglePass.querySelector('.icon-show').hidden = !showing;
    dom.btnTogglePass.querySelector('.icon-hide').hidden = showing;
  });

  dom.authUser.addEventListener('input', () => {
    dom.authUser.setAttribute('aria-invalid', 'false');
    if (!dom.authAlert.hidden) setAlert(dom.authAlert, '');
  });
  dom.authPass.addEventListener('input', () => {
    dom.authPass.setAttribute('aria-invalid', 'false');
    if (!dom.authAlert.hidden) setAlert(dom.authAlert, '');
  });

  dom.authForm.addEventListener('submit', (e) => {
    e.preventDefault();
    if (state.authBusy) return;
    const creds = validateAuthInputs();
    if (!creds) return;
    if (!state.connected) {
      setAlert(dom.authAlert, 'Chưa kết nối tới máy chủ. Vui lòng đợi vài giây rồi thử lại.');
      return;
    }
    state.authBusy = true;
    dom.authSubmit.disabled = true;
    state.pendingAuthUser = creds.user;
    const verb = state.authMode === 'login' ? 'LOGIN' : 'REGISTER';
    sendCommand(`${verb} ${creds.user} ${creds.pass}`);
  });

  dom.btnRefreshRooms.addEventListener('click', () => sendCommand('LIST'));

  for (const btn of dom.filterBtns) {
    btn.addEventListener('click', () => {
      state.filter = btn.dataset.filter;
      for (const b of dom.filterBtns) b.setAttribute('aria-pressed', String(b === btn));
      renderRooms();
    });
  }

  dom.modeCreate.addEventListener('click', () => setCreateMode('create'));
  dom.modePractice.addEventListener('click', () => setCreateMode('practice'));

  for (const btn of dom.presetBtns) {
    btn.addEventListener('click', () => {
      dom.cfgCount.value = btn.dataset.count;
      dom.cfgSeconds.value = btn.dataset.seconds;
      setAlert(dom.createAlert, '');
    });
  }

  dom.createForm.addEventListener('submit', (e) => {
    e.preventDefault();
    const count = Number(dom.cfgCount.value);
    const seconds = Number(dom.cfgSeconds.value);
    if (!Number.isInteger(count) || count < 1 || count > 32) {
      setAlert(dom.createAlert, 'Số câu hỏi phải là số nguyên từ 1 đến 32.');
      dom.cfgCount.focus();
      return;
    }
    if (!Number.isInteger(seconds) || seconds < 1 || seconds > 7200) {
      setAlert(dom.createAlert, 'Thời gian phải là số nguyên từ 1 đến 7200 giây.');
      dom.cfgSeconds.focus();
      return;
    }
    setAlert(dom.createAlert, '');
    const verb = state.createMode === 'create' ? 'CREATE' : 'PRACTICE';
    sendCommand(`${verb} ${count} ${seconds}`);
  });

  dom.btnStartRoom.addEventListener('click', () => sendCommand('START'));
  dom.btnLeaveRoom.addEventListener('click', () => sendCommand('LEAVE'));

  dom.btnPrevQ.addEventListener('click', () => {
    if (!state.exam || state.exam.current <= 1) return;
    state.exam.current--;
    renderCurrentQuestion();
    renderPalette();
  });

  dom.btnNextQ.addEventListener('click', () => {
    if (!state.exam || state.exam.current >= state.exam.count) return;
    state.exam.current++;
    renderCurrentQuestion();
    renderPalette();
  });

  dom.btnOpenSubmit.addEventListener('click', () => {
    if (!state.exam || state.exam.submitted) return;
    const answered = Object.keys(state.exam.answers).length;
    const missing = Math.max(0, state.exam.count - answered);
    dom.dialogSubmitBody.textContent =
      missing > 0
        ? `Bạn đã trả lời ${answered}/${state.exam.count} câu (còn ${missing} câu chưa chọn). Câu bỏ trống tính sai và sau khi nộp bạn không thể sửa bài.`
        : `Bạn đã chọn đáp án cho cả ${state.exam.count} câu. Sau khi nộp bài, bạn sẽ không thể thay đổi lựa chọn.`;
    dom.dialogSubmit.showModal();
  });

  dom.dialogSubmit.addEventListener('close', () => {
    const action = dom.dialogSubmit.returnValue;
    dom.dialogSubmit.returnValue = '';
    if (action === 'confirm' && state.exam && !state.exam.submitted) {
      sendCommand('SUBMIT');
    }
  });

  dom.dialogScores.addEventListener('close', () => {
    dom.dialogScores.returnValue = '';
  });

  dom.btnBackLobby.addEventListener('click', () => {
    state.result = null;
    switchView('lobby');
    sendCommand('LIST');
  });

  document.addEventListener('keydown', (e) => {
    if (state.view !== 'exam' || !state.exam || state.exam.submitted) return;
    if (dom.dialogSubmit.open || dom.dialogScores.open) return;
    if (e.isComposing || e.ctrlKey || e.metaKey || e.altKey) return;
    const el = document.activeElement;
    if (el && (el.tagName === 'TEXTAREA' || el.tagName === 'SELECT' || (el.tagName === 'INPUT' && el.type !== 'radio'))) return;

    const key = e.key.toUpperCase();
    if (['A', 'B', 'C', 'D'].includes(key)) {
      const q = state.exam.questions[state.exam.current - 1];
      if (!q) return;
      e.preventDefault();
      selectAnswer(q.index, key);
      const radio = document.getElementById(`q-${q.index}-opt-${key}`);
      if (radio) radio.checked = true;
    } else if (e.key === 'ArrowLeft' && state.exam.current > 1) {
      e.preventDefault();
      state.exam.current--;
      renderCurrentQuestion();
      renderPalette();
    } else if (e.key === 'ArrowRight' && state.exam.current < state.exam.count) {
      e.preventDefault();
      state.exam.current++;
      renderCurrentQuestion();
      renderPalette();
    }
  });

  installDialogLightDismissFallback();
  connect();
})();
