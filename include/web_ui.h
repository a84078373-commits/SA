#pragma once

#include <Arduino.h>

// Arabic RTL admin panel served by the ESP32 SoftAP web server.
static const char INDEX_HTML[] PROGMEM = R"HTML(
<!DOCTYPE html>
<html lang="ar" dir="rtl">
<head>
  <meta charset="UTF-8" />
  <meta name="viewport" content="width=device-width, initial-scale=1" />
  <title>لوحة تحكم NFC</title>
  <style>
    :root {
      --bg: #0f1720;
      --panel: #182230;
      --line: #2a3a4d;
      --text: #e8eef6;
      --muted: #93a4b8;
      --accent: #1f8f6c;
      --accent-2: #d97706;
      --danger: #c24141;
      --ok: #22a06b;
    }
    * { box-sizing: border-box; }
    body {
      margin: 0;
      font-family: "Segoe UI", Tahoma, sans-serif;
      background:
        radial-gradient(900px 400px at 100% -10%, #1d3a33 0%, transparent 55%),
        radial-gradient(700px 360px at -10% 0%, #2a2418 0%, transparent 50%),
        var(--bg);
      color: var(--text);
      min-height: 100vh;
    }
    header {
      padding: 1.25rem 1.25rem 0.5rem;
      border-bottom: 1px solid var(--line);
      background: rgba(15, 23, 32, 0.85);
      backdrop-filter: blur(8px);
      position: sticky;
      top: 0;
      z-index: 5;
    }
    h1 {
      margin: 0;
      font-size: 1.35rem;
      font-weight: 700;
      letter-spacing: -0.02em;
    }
    .sub {
      color: var(--muted);
      font-size: 0.9rem;
      margin-top: 0.35rem;
    }
    .wrap { max-width: 920px; margin: 0 auto; padding: 1rem 1.25rem 2.5rem; }
    .tabs { display: flex; gap: 0.5rem; margin: 1rem 0; flex-wrap: wrap; }
    .tab {
      border: 1px solid var(--line);
      background: transparent;
      color: var(--text);
      padding: 0.55rem 0.9rem;
      border-radius: 8px;
      cursor: pointer;
    }
    .tab.active { background: var(--accent); border-color: var(--accent); }
    .panel {
      display: none;
      border: 1px solid var(--line);
      background: rgba(24, 34, 48, 0.92);
      border-radius: 12px;
      padding: 1rem;
    }
    .panel.active { display: block; }
    .grid { display: grid; gap: 0.75rem; }
    .row { display: grid; gap: 0.6rem; grid-template-columns: 1fr; }
    @media (min-width: 720px) {
      .row.cols-3 { grid-template-columns: 1.2fr 1.4fr 0.8fr auto; align-items: end; }
      .row.cols-2 { grid-template-columns: 1fr 1fr; }
    }
    label { display: block; font-size: 0.85rem; color: var(--muted); margin-bottom: 0.3rem; }
    input, select, button, textarea {
      width: 100%;
      border-radius: 8px;
      border: 1px solid var(--line);
      background: #101821;
      color: var(--text);
      padding: 0.65rem 0.75rem;
      font: inherit;
    }
    button {
      cursor: pointer;
      background: var(--accent);
      border-color: var(--accent);
      font-weight: 600;
    }
    button.secondary { background: #243246; border-color: var(--line); }
    button.danger { background: var(--danger); border-color: var(--danger); }
    button.small { width: auto; padding: 0.4rem 0.7rem; font-size: 0.85rem; }
    table { width: 100%; border-collapse: collapse; margin-top: 0.75rem; }
    th, td {
      text-align: right;
      padding: 0.65rem 0.4rem;
      border-bottom: 1px solid var(--line);
      font-size: 0.92rem;
      vertical-align: middle;
    }
    th { color: var(--muted); font-weight: 600; }
    .badge {
      display: inline-block;
      padding: 0.15rem 0.5rem;
      border-radius: 999px;
      font-size: 0.75rem;
      font-weight: 700;
    }
    .badge.on { background: rgba(34, 160, 107, 0.2); color: #7ddea8; }
    .badge.off { background: rgba(194, 65, 65, 0.2); color: #f0a0a0; }
    .muted { color: var(--muted); }
    .actions { display: flex; gap: 0.4rem; flex-wrap: wrap; }
    .status-box {
      display: grid;
      gap: 0.5rem;
      grid-template-columns: 1fr;
    }
    @media (min-width: 640px) {
      .status-box { grid-template-columns: 1fr 1fr; }
    }
    .stat {
      border: 1px solid var(--line);
      border-radius: 10px;
      padding: 0.8rem;
      background: #121b26;
    }
    .stat b { display: block; font-size: 1.05rem; margin-top: 0.2rem; word-break: break-all; }
    .toast {
      position: fixed;
      bottom: 1rem;
      left: 50%;
      transform: translateX(-50%);
      background: #0b1220;
      border: 1px solid var(--line);
      padding: 0.7rem 1rem;
      border-radius: 999px;
      display: none;
      z-index: 20;
    }
    .toast.show { display: block; }
    .hint {
      font-size: 0.85rem;
      color: var(--muted);
      margin: 0.4rem 0 0;
    }
    .log-line {
      font-family: ui-monospace, Consolas, monospace;
      font-size: 0.8rem;
      white-space: pre-wrap;
      word-break: break-word;
      border-bottom: 1px dashed var(--line);
      padding: 0.45rem 0;
    }
  </style>
</head>
<body>
  <header>
    <div class="wrap" style="padding-top:0;padding-bottom:1rem;">
      <h1>لوحة تحكم الدخول NFC</h1>
      <p class="sub">إدارة المستخدمين والسجلات من المتصفح عبر شبكة الجهاز</p>
    </div>
  </header>

  <div class="wrap">
    <div class="tabs">
      <button class="tab active" data-tab="users">المستخدمون</button>
      <button class="tab" data-tab="logs">السجلات</button>
      <button class="tab" data-tab="status">الحالة</button>
    </div>

    <section id="users" class="panel active">
      <h2 style="margin-top:0;font-size:1.1rem;">إضافة / تحديث مستخدم</h2>
      <div class="row cols-3">
        <div>
          <label>UID البطاقة</label>
          <input id="uid" placeholder="مثال: A1B2C3D4" />
        </div>
        <div>
          <label>الاسم</label>
          <input id="name" placeholder="اسم المستخدم" />
        </div>
        <div>
          <label>الحالة</label>
          <select id="active">
            <option value="1">نشط</option>
            <option value="0">موقوف</option>
          </select>
        </div>
        <div>
          <button id="saveUser">حفظ</button>
        </div>
      </div>
      <p class="hint">مرّر البطاقة على القارئ ثم اضغط «استخدم آخر بطاقة» لتعبئة الـ UID تلقائياً.</p>
      <div class="actions" style="margin-top:0.75rem;">
        <button class="secondary small" id="useLastUid">استخدم آخر بطاقة</button>
        <button class="secondary small" id="refreshUsers">تحديث القائمة</button>
      </div>

      <table>
        <thead>
          <tr>
            <th>الاسم</th>
            <th>UID</th>
            <th>الحالة</th>
            <th>إجراء</th>
          </tr>
        </thead>
        <tbody id="usersBody">
          <tr><td colspan="4" class="muted">جاري التحميل...</td></tr>
        </tbody>
      </table>
    </section>

    <section id="logs" class="panel">
      <div class="actions">
        <button class="secondary small" id="refreshLogs">تحديث السجلات</button>
        <button class="danger small" id="clearLogs">مسح السجلات</button>
      </div>
      <div id="logsBox" style="margin-top:0.75rem;">
        <div class="muted">جاري التحميل...</div>
      </div>
    </section>

    <section id="status" class="panel">
      <div class="status-box" id="statusBox"></div>
      <p class="hint" style="margin-top:1rem;">
        إعداد شبكة البيت يتم عبر USB (Serial). بعد الاتصال افتح العنوان الظاهر هنا من نفس شبكة الواي فاي.
      </p>
    </section>
  </div>

  <div class="toast" id="toast"></div>

  <script>
    const toastEl = document.getElementById('toast');
    function toast(msg) {
      toastEl.textContent = msg;
      toastEl.classList.add('show');
      setTimeout(() => toastEl.classList.remove('show'), 2200);
    }

    document.querySelectorAll('.tab').forEach(btn => {
      btn.addEventListener('click', () => {
        document.querySelectorAll('.tab').forEach(b => b.classList.remove('active'));
        document.querySelectorAll('.panel').forEach(p => p.classList.remove('active'));
        btn.classList.add('active');
        document.getElementById(btn.dataset.tab).classList.add('active');
      });
    });

    async function api(url, options) {
      const res = await fetch(url, options);
      const data = await res.json().catch(() => ({}));
      if (!res.ok) throw new Error(data.error || 'فشل الطلب');
      return data;
    }

    async function loadUsers() {
      const data = await api('/api/users');
      const body = document.getElementById('usersBody');
      const users = data.users || [];
      if (!users.length) {
        body.innerHTML = '<tr><td colspan="4" class="muted">لا يوجد مستخدمون بعد</td></tr>';
        return;
      }
      body.innerHTML = users.map(u => `
        <tr>
          <td>${escapeHtml(u.name || '')}</td>
          <td><code>${escapeHtml(u.uid || '')}</code></td>
          <td><span class="badge ${u.active ? 'on' : 'off'}">${u.active ? 'نشط' : 'موقوف'}</span></td>
          <td class="actions">
            <button class="secondary small" onclick="toggleUser('${escapeAttr(u.uid)}', ${u.active ? 0 : 1}, '${escapeAttr(u.name || '')}')">${u.active ? 'إيقاف' : 'تفعيل'}</button>
            <button class="danger small" onclick="deleteUser('${escapeAttr(u.uid)}')">حذف</button>
          </td>
        </tr>
      `).join('');
    }

    function escapeHtml(s) {
      return String(s).replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
    }
    function escapeAttr(s) {
      return String(s).replace(/\\/g, '\\\\').replace(/'/g, "\\'");
    }

    async function saveUser() {
      const uid = document.getElementById('uid').value.trim().toUpperCase();
      const name = document.getElementById('name').value.trim();
      const active = Number(document.getElementById('active').value);
      if (!uid || !name) {
        toast('أدخل UID والاسم');
        return;
      }
      await api('/api/users', {
        method: 'POST',
        headers: {'Content-Type': 'application/json'},
        body: JSON.stringify({ uid, name, active })
      });
      toast('تم حفظ المستخدم');
      document.getElementById('name').value = '';
      await loadUsers();
    }

    async function toggleUser(uid, active, name) {
      await api('/api/users', {
        method: 'POST',
        headers: {'Content-Type': 'application/json'},
        body: JSON.stringify({ uid, name, active })
      });
      toast(active ? 'تم التفعيل' : 'تم الإيقاف');
      await loadUsers();
    }

    async function deleteUser(uid) {
      if (!confirm('حذف هذا المستخدم؟')) return;
      await api('/api/users?uid=' + encodeURIComponent(uid), { method: 'DELETE' });
      toast('تم الحذف');
      await loadUsers();
    }

    async function useLastUid() {
      const data = await api('/api/last_scan');
      if (!data.uid) {
        toast('لا توجد بطاقة ممسوحة بعد');
        return;
      }
      document.getElementById('uid').value = data.uid;
      toast('تم تعبئة UID: ' + data.uid);
    }

    async function loadLogs() {
      const data = await api('/api/logs');
      const box = document.getElementById('logsBox');
      const lines = data.logs || [];
      if (!lines.length) {
        box.innerHTML = '<div class="muted">لا توجد سجلات</div>';
        return;
      }
      box.innerHTML = lines.slice().reverse().map(l => `<div class="log-line">${escapeHtml(l)}</div>`).join('');
    }

    async function clearLogs() {
      if (!confirm('مسح كل السجلات؟')) return;
      await api('/api/logs/clear', { method: 'POST' });
      toast('تم مسح السجلات');
      await loadLogs();
    }

    async function loadStatus() {
      const s = await api('/api/status');
      document.getElementById('statusBox').innerHTML = `
        <div class="stat"><span class="muted">وضع الشبكة</span><b>${escapeHtml(s.mode === 'sta' ? 'شبكة البيت (STA)' : 'نقطة وصول مؤقتة (AP)')}</b></div>
        <div class="stat"><span class="muted">عنوان الواجهة</span><b>${escapeHtml(s.url || ('http://' + s.ip))}</b></div>
        <div class="stat"><span class="muted">اسم الشبكة</span><b>${escapeHtml(s.ssid || '—')}</b></div>
        <div class="stat"><span class="muted">كلمة المرور</span><b>${escapeHtml(s.password || '—')}</b></div>
        <div class="stat"><span class="muted">آخر بطاقة</span><b>${escapeHtml(s.last_uid || '—')}</b></div>
        <div class="stat"><span class="muted">عدد المستخدمين</span><b>${s.user_count}</b></div>
      `;
    }

    document.getElementById('saveUser').onclick = () => saveUser().catch(e => toast(e.message));
    document.getElementById('refreshUsers').onclick = () => loadUsers().catch(e => toast(e.message));
    document.getElementById('useLastUid').onclick = () => useLastUid().catch(e => toast(e.message));
    document.getElementById('refreshLogs').onclick = () => loadLogs().catch(e => toast(e.message));
    document.getElementById('clearLogs').onclick = () => clearLogs().catch(e => toast(e.message));

    Promise.all([loadUsers(), loadLogs(), loadStatus()]).catch(e => toast(e.message));
    setInterval(() => {
      if (document.getElementById('status').classList.contains('active')) {
        loadStatus().catch(() => {});
      }
    }, 4000);
  </script>
</body>
</html>
)HTML";
