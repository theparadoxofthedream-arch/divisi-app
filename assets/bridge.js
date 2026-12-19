/* Divisi â pont entre l'interface (page exacte) et le moteur natif.
   Aucun Ã©lÃ©ment visuel n'est ajoutÃ© : le script ne fait que brancher les
   commandes existantes et Ã©crire le temps / l'Ã©tat de lecture. */
(function () {
  var B = window.__JUCE__ && window.__JUCE__.backend;

  function send(cmd, data) {
    if (!B) return;
    var payload = { cmd: cmd };
    if (data) for (var k in data) payload[k] = data[k];
    try { B.emitEvent('divisi', payload); } catch (e) {}
  }

  function fmt(ticks) {
    ticks = Math.max(0, Math.floor(ticks || 0));
    var bar = Math.floor(ticks / 16) + 1;
    var beat = Math.floor((ticks % 16) / 4) + 1;
    var tick = (ticks % 4) * 240;
    return String(bar).padStart(3, '0') + '.' + String(beat).padStart(2, '0') + '.' + String(tick).padStart(3, '0');
  }

  /* -------- transport : le moteur remplace le minuteur de la maquette -------- */
  /* ---- MIDI : le fichier est lu et ecrit par le moteur, la page recoit les notes ---- */
  window.__divisiMidi = null;
  window.__divisiMidiImport = function (data) {
    window.__divisiMidi = data || null;
    try {
      if (typeof window.onDivisiMidiImport === 'function') window.onDivisiMidiImport(window.__divisiMidi);
      else window.dispatchEvent(new CustomEvent('divisi:midi-import', { detail: window.__divisiMidi }));
    } catch (e) {}
  };
  window.importMidi = function () { send('midi.import'); };
  window.exportMidi = function (data) { send('midi.export', { data: data || window.__divisiMidi }); };

  window.togglePlay = function () { send('play'); };
  window.stop = function () { send('stop'); };
  window.rewind = function () { send('rewind'); };

  window.__divisiOnState = function (state) {
    if (!state) return;
    window.__DIVISI_STATE = state;

    var posEl = document.getElementById('pos');
    if (posEl) posEl.textContent = fmt(state.ticks);

    var bpmEl = document.querySelector('.bpmval');
    if (bpmEl && state.bpm) {
      var txt = Number(state.bpm).toFixed(2).replace('.', ',');
      if (bpmEl.textContent !== txt) bpmEl.textContent = txt;
    }

    var playBtn = document.getElementById('play');
    if (playBtn) {
      var want = state.playing ? '\u2759\u2759' : '\u25B6';
      if (playBtn.innerHTML !== want) playBtn.innerHTML = want;
      playBtn.classList.toggle('on', !!state.playing);
    }

    var recBtn = document.getElementById('dRec');
    if (recBtn) recBtn.classList.toggle('on', !!state.recording);

    var ph = document.getElementById('ph');
    if (ph) {
      var bar = Math.max(0, (state.ticks || 0) / 16);
      ph.style.left = (bar * 74) + 'px';
    }

    var tgt = document.getElementById('bktgt');
    if (tgt && !tgt.options.length) tgt.innerHTML = trackOptions();
  };

  window.__divisiToast = function (message) {
    var el = document.getElementById('bktoast');
    if (!el) { console.log('[Divisi] ' + message); return; }
    el.textContent = message;
    el.classList.add('on');
    setTimeout(function () { el.classList.remove('on'); }, 2600);
  };

  /* -------- piste sÃ©lectionnÃ©e et menu instrument -------- */
  function rowIndex(row) {
    if (!row || !row.parentElement) return -1;
    return Array.prototype.indexOf.call(row.parentElement.children, row);
  }

  document.addEventListener('contextmenu', function (e) {
    var row = e.target.closest ? e.target.closest('#rows > *, #tracklist > *') : null;
    if (!row) return;
    e.preventDefault();
    send('menu', { index: rowIndex(row) });
  }, true);

  document.addEventListener('click', function (e) {
    var row = e.target.closest ? e.target.closest('#rows > *, #tracklist > *') : null;
    if (row) send('select', { index: rowIndex(row) });
  }, true);

  /* -------- boutons de la barre d'outils -------- */
  document.addEventListener('click', function (e) {
    var button = e.target.closest ? e.target.closest('button[title]') : null;
    if (!button) return;
    var title = button.getAttribute('title') || '';

    if (title === 'Nouveau projet')        { e.preventDefault(); send('open'); }
    else if (title === 'Enregistrer')      { e.preventDefault(); send('save'); }
    else if (title === 'Enregistrer sous') { e.preventDefault(); send('saveAs'); }
  }, true);

  /* -------- tempo : clic sur le badge -------- */
  document.addEventListener('click', function (e) {
    var pill = e.target.closest ? e.target.closest('.bpmpill') : null;
    if (!pill) return;
    var current = (window.__DIVISI_STATE && window.__DIVISI_STATE.bpm) || 140;
    var value = window.prompt('Tempo (BPM)', String(current).replace('.', ','));
    if (!value) return;
    var bpm = parseFloat(String(value).replace(',', '.'));
    if (!isNaN(bpm)) send('tempo', { value: bpm });
  }, true);

  /* ============================================================
     BANQUES â les bibliothÃ¨ques rÃ©elles remplacent la maquette.
     MÃªme balisage, mÃªmes classes : seules les donnÃ©es changent.
     ============================================================ */
  var DBANKS = null;
  var banksPushes = 0;
  var loadedPaths = {};
  var pendingPath = null;

  function esc(s) {
    return String(s == null ? '' : s).replace(/[&<>"]/g, function (c) {
      return { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c];
    });
  }

  function trackOptions(selected) {
    var state = window.__DIVISI_STATE;
    var tracks = (state && state.tracks) || [];
    var out = '';

    for (var i = 0; i < tracks.length; i++)
      out += '<option value="' + i + '"' + (i === selected ? ' selected' : '') + '>' + esc(tracks[i].name) + '</option>';

    if (!out) out = '<option value="0">Pupitre 1</option>';
    return out;
  }

  window.__divisiBanks = function (data) {
    banksPushes++;
    DBANKS = data || { libraries: [] };
    renderBanks();
  };

  window.__divisiBankResult = function (ok, message) {
    if (message) window.__divisiToast(message);
    if (ok && pendingPath) loadedPaths[pendingPath] = true;
    pendingPath = null;
    renderBanks();
  };

  window.renderBanks = function () {
    var list = document.getElementById('bklist');
    if (!list) return;

    if (!window.BKD) window.BKD = { bank: 0, ins: 0, q: '', target: 0 };
    var bk = window.BKD;

    var libs = DBANKS ? (DBANKS.libraries || []) : null;

    if (!libs || (libs.length === 0 && banksPushes < 2)) {
      list.innerHTML = '<div class="bkl"><span class="nm">Lecture des bibliothÃ¨ques<i>registre de Kontakt</i></span></div>';
      return;
    }

    var count = document.getElementById('bkcount');
    if (count) count.textContent = libs.length;

    if (!libs.length) {
      list.innerHTML = '<div class="bkl"><span class="nm">Aucune bibliothÃ¨que<i>installez une banque dans Kontakt</i></span></div>';
      var head0 = document.getElementById('bkhead');
      if (head0) head0.textContent = 'Kontakt Â· 0';
      var table0 = document.getElementById('bktabwrap');
      if (table0) table0.innerHTML = '';
      var det0 = document.getElementById('bkdet');
      if (det0) {
        det0.innerHTML = '<h3>Aucune banque</h3><div class="sub">Divisi lit les bibliothÃ¨ques installÃ©es dans Kontakt, pas des exemples.</div>' +
          '<button class="bkbtn" id="bkrescan" style="width:100%;padding:6px">Rescanner les dossiers</button>';
        var again = document.getElementById('bkrescan');
        if (again) again.onclick = function () { send('banks.scan'); };
      }
      return;
    }

    if (bk.bank >= libs.length) { bk.bank = 0; bk.ins = 0; }
    var lib = libs[bk.bank];

    list.innerHTML = libs.map(function (x, i) {
      var on = (bk.bank === i);
      return '<div class="bkl' + (on ? ' on' : '') + '" data-b="' + i + '">' +
        '<span class="d" style="background:' + (x.ok ? '#BEEBAB' : '#EFD79A') + ';border:1px solid ' + (x.ok ? '#4E7A44' : '#A98B32') + '"></span>' +
        '<span class="nm">' + esc(x.ed) + '<i>' + esc(x.n) + '</i></span><span class="sz">' + esc(x.size) + '</span></div>';
    }).join('');

    var instruments = lib.ins || [];
    var filtered = instruments.map(function (x, i) { return { x: x, i: i }; }).filter(function (o) {
      return !bk.q || (o.x.name || '').toLowerCase().indexOf(bk.q.toLowerCase()) >= 0;
    });

    var head = document.getElementById('bkhead');
    if (head) head.textContent = lib.eng + ' Â· ' + instruments.length;

    var table = document.getElementById('bktabwrap');
    if (table) {
      table.innerHTML = '<table class="bktab"><thead><tr><th>Instrument</th><th>Art.</th><th>Taille</th><th>Ãtat</th><th></th></tr></thead><tbody>' +
        filtered.map(function (o) {
          var x = o.x, i = o.i;
          var done = loadedPaths[x.path] || x.loaded;
          return '<tr class="bkrow' + (bk.ins === i ? ' on' : '') + '" data-i="' + i + '">' +
            '<td class="nmc">' + esc(x.name) + '</td><td>' + esc(x.art) + '</td><td>' + esc(x.size) + '</td>' +
            '<td>' + (done ? '<span class="badge ok">chargÃ©</span>' : '<span class="badge">sur disque</span>') + '</td>' +
            '<td><button class="bkbtn" data-load="' + i + '">Charger</button></td></tr>';
        }).join('') + '</tbody></table>';
    }

    var current = instruments[bk.ins] || instruments[0];
    var detail = document.getElementById('bkdet');

    if (detail && current) {
      detail.innerHTML =
        '<h3>' + esc(current.name) + '</h3><div class="sub">' + esc(lib.ed) + ' Â· ' + esc(lib.n) + '</div>' +
        '<div class="kv2"><span>Moteur</span><span>' + esc(lib.eng) + '</span></div>' +
        '<div class="kv2"><span>Articulations</span><span>' + esc(current.art) + '</span></div>' +
        '<div class="kv2"><span>Taille</span><span>' + esc(current.size) + '</span></div>' +
        '<div class="kv2"><span>Micros</span><span>' + esc(current.mics) + '</span></div>' +
        '<div class="kv2"><span>Pupitre cible</span><select id="bktgt">' + trackOptions(bk.target) + '</select></div>' +
        '<div class="bkpath">' + esc(current.path) + '</div>' +
        '<button class="bkbtn go" id="bkload" style="width:100%;padding:6px">Charger dans le pupitre</button>' +
        '<button class="bkbtn" id="bkdrag" style="width:100%;margin-top:5px">Glisser le fichier dans Kontakt</button>' +
        '<button class="bkbtn" id="bkrev" style="width:100%;margin-top:5px">Montrer le fichier</button>' +
        '<button class="bkbtn" id="bknew" style="width:100%;margin-top:5px">Charger et crÃ©er une piste</button>' +
        '<div class="bkfoot">Le fichier .nki est dÃ©posÃ© dans Kontakt, comme un glisser-dÃ©poser.</div>';
    }

    Array.prototype.forEach.call(list.querySelectorAll('[data-b]'), function (el) {
      el.onclick = function () { bk.bank = +el.getAttribute('data-b'); bk.ins = 0; renderBanks(); };
    });

    Array.prototype.forEach.call(document.querySelectorAll('#bktabwrap .bkrow'), function (el) {
      el.onclick = function (ev) {
        if (ev.target.getAttribute && ev.target.getAttribute('data-load') !== null) return;
        bk.ins = +el.getAttribute('data-i');
        renderBanks();
      };
    });

    Array.prototype.forEach.call(document.querySelectorAll('#bktabwrap [data-load]'), function (el) {
      el.onclick = function (ev) { ev.stopPropagation(); window.loadBank(+el.getAttribute('data-load')); };
    });

    var target = document.getElementById('bktgt');
    if (target) target.onchange = function () { bk.target = +target.value; };

    var load = document.getElementById('bkload');
    if (load) load.onclick = function () { window.loadBank(bk.ins); };

    var drag = document.getElementById('bkdrag');
    if (drag) drag.onclick = function () {
      var i = (DBANKS.libraries[bk.bank].ins || [])[bk.ins];
      if (!i) return;
      send('bank.drag', { path: i.path });
      window.__divisiToast('Glissez le fichier sur la fenêtre de Kontakt, puis relâchez.');
    };

    var rev = document.getElementById('bkrev');
    if (rev) rev.onclick = function () {
      var i = (DBANKS.libraries[bk.bank].ins || [])[bk.ins];
      if (!i) return;
      send('bank.reveal', { path: i.path });
    };

    var create = document.getElementById('bknew');
    if (create) create.onclick = function () {
      var st = window.__DIVISI_STATE;
      var free = 0;
      if (st && st.tracks) {
        for (var k = 0; k < st.tracks.length; k++) if (!st.tracks[k].plugin) { free = k; break; }
      }
      bk.target = free;
      window.loadBank(bk.ins);
    };
  };

  window.loadBank = function (i) {
    var libs = DBANKS ? (DBANKS.libraries || []) : [];
    var lib = libs[window.BKD.bank];
    if (!lib) return;

    var ins = (lib.ins || [])[i];
    if (!ins) return;

    pendingPath = ins.path;
    send('bank.load', { path: ins.path, track: window.BKD.target || 0 });
    window.__divisiToast('Envoi de Â« ' + ins.name + ' Â» Ã  Kontaktâ¦');
  };

  document.addEventListener('click', function (e) {
    if (!e.target.closest) return;
    if (e.target.closest('#bkscan')) send('banks.scan');
  }, true);

  /* -------- dÃ©marrage -------- */
  function boot() { send('ready'); }

  if (document.readyState === 'complete' || document.readyState === 'interactive') setTimeout(boot, 60);
  else document.addEventListener('DOMContentLoaded', function () { setTimeout(boot, 60); });

  window.addEventListener('load', boot);
})();

/* ================================================================
   COUCHE DE CORRECTION — décembre 2026
   Corrige les points signalés sans rien retirer de la maquette.
   Tout est enveloppé : une erreur ici ne casse jamais la page.
   ================================================================ */
(function () {
  if (window.__divisiFix) return;
  window.__divisiFix = true;

  var $ = function (s, r) { try { return (r || document).querySelector(s); } catch (e) { return null; } };
  var $$ = function (s, r) { try { return [].slice.call((r || document).querySelectorAll(s)); } catch (e) { return []; } };
  var state = function () { return window.__DIVISI_STATE || {}; };
  var ui = {};

  function say(msg) { try { window.__divisiToast ? window.__divisiToast(msg) : console.log('[Divisi] ' + msg); } catch (e) {} }

  /* ---------- 7. transport centré ---------- */
  function css() {
    var s = document.createElement('style');
    s.textContent = [
      '[class*="transport" i]:not(.transportrow){display:flex!important;align-items:center!important;justify-content:center!important;gap:8px!important}',
      '[class*="transport" i] > *{margin-left:0!important;margin-right:0!important;flex:0 0 auto}',
      '#ph{transition:none!important;will-change:transform}',
      '.divisi-master{min-width:74px;display:flex;flex-direction:column;gap:4px;align-items:center;padding:6px 4px;border-left:2px solid #8E9CAD}',
      '.divisi-master .lab{font:600 9px/1.2 system-ui;letter-spacing:.06em;color:#5D6B79}',
      '.divisi-master .fader{writing-mode:vertical-lr;direction:rtl;width:18px;height:110px}',
      '.divisi-panel{position:fixed;top:0;right:0;height:100%;width:320px;background:#F2F5F8;border-left:2px solid #8E9CAD;z-index:99999;display:none;flex-direction:column;font:12px system-ui;color:#1B2733;box-shadow:-6px 0 18px rgba(0,0,0,.18)}',
      '.divisi-panel.on{display:flex}',
      '.divisi-panel h4{margin:0;padding:10px 12px;background:#415A90;color:#fff;font:600 12px system-ui;display:flex;justify-content:space-between;align-items:center}',
      '.divisi-panel h4 button{background:transparent;border:0;color:#fff;font-size:16px;cursor:pointer}',
      '.divisi-panel .body{padding:10px 12px;overflow:auto;display:flex;flex-direction:column;gap:8px}',
      '.divisi-panel .row{display:flex;gap:6px;align-items:center;justify-content:space-between;background:#fff;border:1px solid #C8D1D9;border-radius:6px;padding:6px 8px}',
      '.divisi-panel .ins{display:flex;flex-direction:column;gap:4px}',
      '.divisi-panel .ins .it{display:flex;justify-content:space-between;background:#fff;border:1px solid #C8D1D9;border-radius:6px;padding:5px 8px}',
      '.divisi-btn{background:#415A90;color:#fff;border:0;border-radius:6px;padding:7px 10px;font:600 11px system-ui;cursor:pointer}',
      '.divisi-btn.alt{background:#fff;color:#1B2733;border:1px solid #8E9CAD}',
      '.divisi-btn:active{transform:translateY(1px)}',
      'body.divisi-mix-wide [class*="mxstrip" i],body.divisi-mix-wide .mzi{min-width:132px!important}',
      'body.divisi-mix-narrow [class*="mxstrip" i],body.divisi-mix-narrow .mzi{min-width:52px!important}',
      '.divisi-tools{display:flex;gap:4px;margin-left:6px}',
      '.divisi-tools .divisi-btn{padding:4px 7px;font-size:10px}'
    ].join('\n');
    (document.head || document.documentElement).appendChild(s);
  }

  /* ---------- 2. placer la tête de lecture ---------- */
  function beatsFromX(x, el) {
    var st = state();
    var rect = el.getBoundingClientRect();
    var ppb = st.pxPerBeat || 74 / 4;          /* 74 px par mesure, 4 temps */
    var beats = Math.max(0, (x - rect.left) / ppb);
    return Math.round(beats * 4) / 4;          /* au seizième */
  }

  function bindSeek() {
    var zones = $$('#ruler, .ruler, [class*="ruler" i], #flvbars, [class*="timebar" i]');
    zones.forEach(function (el) {
      if (el.__divisiSeek) return;
      el.__divisiSeek = true;
      el.style.cursor = 'ew-resize';
      var dragging = false;
      function go(ev) {
        var b = beatsFromX(ev.clientX, el);
        send('seek', { beats: b });
        var ph = $('#ph');
        if (ph && ev.clientX) ph.style.left = (b * 74 / 4) + 'px';
      }
      el.addEventListener('pointerdown', function (ev) { dragging = true; go(ev); try { el.setPointerCapture(ev.pointerId); } catch (e) {} });
      el.addEventListener('pointermove', function (ev) { if (dragging) go(ev); });
      el.addEventListener('pointerup', function () { dragging = false; });
    });
  }

  /* ---------- 4. panneau de piste au double-clic ---------- */
  function panel() {
    var p = $('#divisiPanel');
    if (p) return p;
    p = document.createElement('div');
    p.id = 'divisiPanel';
    p.className = 'divisi-panel';
    p.innerHTML = '<h4><span id="divisiPanelTitle">Piste</span><button type="button" id="divisiPanelClose">×</button></h4><div class="body" id="divisiPanelBody"></div>';
    document.body.appendChild(p);
    p.querySelector('#divisiPanelClose').onclick = function () { p.classList.remove('on'); };
    return p;
  }

  function trackIndex(row) {
    if (!row || !row.parentElement) return -1;
    return [].indexOf.call(row.parentElement.children, row);
  }

  function openTrack(i) {
    var p = panel(), body = p.querySelector('#divisiPanelBody');
    var st = state();
    var t = (st.tracks || [])[i] || { name: 'Piste ' + (i + 1) };
    p.querySelector('#divisiPanelTitle').textContent = t.name || ('Piste ' + (i + 1));
    var ins = t.inserts || [];

    body.innerHTML =
      '<div class="row"><span>Instrument</span><b>' + esc(t.plugin || 'aucun') + '</b></div>' +
      '<button class="divisi-btn" id="dpIns">Ajouter un effet</button>' +
      '<div class="ins" id="dpInsList"></div>' +
      '<button class="divisi-btn alt" id="dpBank">Charger une banque Kontakt…</button>' +
      '<button class="divisi-btn alt" id="dpPlugin">Charger un instrument VST3…</button>' +
      '<div class="row"><span>Volume</span><input id="dpVol" type="range" min="0" max="100" value="' + Math.round((t.gain == null ? 1 : t.gain) * 100) + '"></div>' +
      '<div class="row"><span>Panoramique</span><input id="dpPan" type="range" min="-100" max="100" value="' + Math.round((t.pan || 0) * 100) + '"></div>';

    var list = body.querySelector('#dpInsList');
    list.innerHTML = ins.length ? ins.map(function (x, k) {
      return '<div class="it"><span>' + (k + 1) + '. ' + esc(x.name || 'Effet') + '</span><span>' + (x.bypass ? 'contourné' : 'actif') + '</span></div>';
    }).join('') : '<div class="it"><span>Aucun effet</span><span>—</span></div>';

    body.querySelector('#dpIns').onclick = function () { send('inserts.menu', { index: i }); };
    body.querySelector('#dpBank').onclick = function () { send('banks.scan'); say('Choisissez la banque dans le panneau Kontakt.'); };
    body.querySelector('#dpPlugin').onclick = function () { send('menu', { index: i }); };
    body.querySelector('#dpVol').oninput = function () { send('gain', { index: i, value: this.value / 100 }); };
    body.querySelector('#dpPan').oninput = function () { send('pan', { index: i, value: this.value / 100 }); };

    p.classList.add('on');
    send('select', { index: i });
  }

  function esc(s) { return String(s == null ? '' : s).replace(/[&<>"]/g, function (c) { return { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]; }); }

  function bindTrackDouble() {
    document.addEventListener('dblclick', function (e) {
      var row = e.target.closest ? e.target.closest('#rows > *, #tracklist > *') : null;
      if (!row) return;
      e.preventDefault(); e.stopPropagation();
      openTrack(trackIndex(row));
    }, true);
  }

  /* ---------- 5. master dans le mixeur ---------- */
  function masterStrip() {
    var mix = $('#mix') || $('[class*="mixer" i]');
    if (!mix || $('#divisiMaster')) return;
    var el = document.createElement('div');
    el.id = 'divisiMaster';
    el.className = 'divisi-master';
    el.innerHTML = '<div class="lab">MASTER</div><input class="fader" id="divisiMasterFader" type="range" min="0" max="100" value="85"><div class="lab" id="divisiMasterVal">-1,4 dB</div>';
    mix.appendChild(el);
    var f = el.querySelector('#divisiMasterFader');
    f.oninput = function () {
      send('master.gain', { value: this.value / 100 });
      var db = this.value > 0 ? (20 * Math.log10(this.value / 100)).toFixed(1).replace('.', ',') : '-∞';
      el.querySelector('#divisiMasterVal').textContent = db + ' dB';
    };
  }

  /* ---------- 6. personnalisation ---------- */
  function tools() {
    var bar = $('#fbar') || $('[class*="toolbar" i]');
    if (!bar || $('#divisiTools')) return;
    var box = document.createElement('div');
    box.id = 'divisiTools';
    box.className = 'divisi-tools';
    box.innerHTML =
      '<button class="divisi-btn" id="dRec" title="Enregistrement">● Rec</button>' +
      '<button class="divisi-btn alt" id="dWav" title="Exporter l’audio">WAV</button>' +
      '<button class="divisi-btn" id="dPerso" title="Personnalisation">Personnalisation</button>' +
      '<button class="divisi-btn alt" id="dTpl" title="Templates">Templates</button>' +
      '<button class="divisi-btn alt" id="dTrack" title="Ajouter une piste">+ Piste</button>' +
      '<button class="divisi-btn alt" id="dScale" title="Gamme">Gamme</button>' +
      '<button class="divisi-btn alt" id="dPlug" title="Plugins VST3">Plugins</button>';
    bar.appendChild(box);

    box.querySelector('#dRec').onclick = function () {
      send('record');
      this.classList.toggle('on');
    };
    box.querySelector('#dWav').onclick = function () { send('export.wav'); };
    box.querySelector('#dTrack').onclick = function () { send('track.add', { name: '' }); };
    box.querySelector('#dTpl').onclick = function () { send('template.menu'); };
    box.querySelector('#dScale').onclick = function () { openScale(); };
    box.querySelector('#dPerso').onclick = function () { openPerso(); };
    box.querySelector('#dPlug').onclick = function () { openPlugins(); };
  }

  /* ---------- 6b. analyseur de plugins (VST3) ---------- */
  var DPLUG = { list: [], selected: 0 };

  function openPlugins() {
    var p = panel(), body = p.querySelector('#divisiPanelBody');
    p.querySelector('#divisiPanelTitle').textContent = 'Plugins VST3';
    body.innerHTML =
      '<input id="dpq" placeholder="Filtrer…" style="width:100%;padding:5px;margin-bottom:6px;border:1px solid #9AA8BC;border-radius:3px">' +
      '<div class="row"><span>Sur la piste</span><b id="dpt">—</b></div>' +
      '<button class="divisi-btn" id="dpscan">Réanalyser les VST3</button>' +
      '<div id="dplist" style="max-height:240px;overflow:auto;margin-top:6px"></div>';
    body.querySelector('#dpscan').onclick = function () { send('scan'); send('plugins.get'); };
    body.querySelector('#dpq').oninput = renderPlugins;
    p.classList.add('on');
    send('plugins.get');
    renderPlugins();
  }

  function renderPlugins() {
    var box = document.getElementById('dplist');
    if (!box) return;
    var q = (document.getElementById('dpq') || {}).value || '';
    q = q.toLowerCase();
    var rows = DPLUG.list.filter(function (p) {
      return !q || (p.n + ' ' + p.ed + ' ' + p.cat).toLowerCase().indexOf(q) >= 0;
    });
    var tt = document.getElementById('dpt');
    if (tt) tt.textContent = 'piste ' + (DPLUG.selected + 1);

    if (!rows.length) { box.innerHTML = '<div style="padding:6px;opacity:.6">Aucun VST3 — clique Réanalyser</div>'; return; }

    box.innerHTML = rows.map(function (p) {
      return '<div class="dprow" data-i="' + p.i + '" style="padding:4px 6px;border-bottom:1px solid #D6DEE8;cursor:pointer">' +
             '<b>' + p.n + '</b><br><span style="font-size:11px;opacity:.7">' + p.ed + ' · ' + (p.ins ? 'instrument' : 'effet') + '</span></div>';
    }).join('');

    Array.prototype.forEach.call(box.querySelectorAll('.dprow'), function (r) {
      r.onclick = function () {
        send('plugin.add', { index: +this.getAttribute('data-i'), track: DPLUG.selected });
        say('Chargement…');
      };
    });
  }

  window.__divisiPlugins = function (data) {
    if (!data) return;
    DPLUG.list = data.plugins || [];
    DPLUG.selected = data.selected || 0;
    renderPlugins();
  };

  var ACCENTS = ['#415A90', '#2F6F5E', '#8A3B4A', '#6B4A8A', '#A2662A', '#1B2733'];

  function openPerso() {
    var p = panel(), body = p.querySelector('#divisiPanelBody');
    p.querySelector('#divisiPanelTitle').textContent = 'Personnalisation';
    body.innerHTML =
      '<div class="row"><span>Accent</span><span id="dpAcc"></span></div>' +
      '<div class="row"><span>Densité</span><select id="dpDens"><option value="1">Normale</option><option value=".88">Compacte</option><option value="1.12">Confort</option></select></div>' +
      '<div class="row"><span>Mode du mixeur</span><span><button class="divisi-btn alt" id="dpN">Étroit</button> <button class="divisi-btn alt" id="dpW">Large</button></span></div>' +
      '<button class="divisi-btn" id="dpReset">Réinitialiser l’apparence</button>';

    var acc = body.querySelector('#dpAcc');
    acc.innerHTML = ACCENTS.map(function (c) {
      return '<button class="divisi-btn" data-c="' + c + '" style="background:' + c + ';width:22px;height:22px;padding:0;margin-left:4px"></button>';
    }).join('');
    $$('#dpAcc [data-c]').forEach(function (b) {
      b.onclick = function () { applyAccent(b.getAttribute('data-c')); };
    });
    body.querySelector('#dpDens').onchange = function () { document.documentElement.style.setProperty('--dens', this.value); };
    body.querySelector('#dpN').onclick = function () { setMix('narrow'); };
    body.querySelector('#dpW').onclick = function () { setMix('wide'); };
    body.querySelector('#dpReset').onclick = function () { applyAccent('#415A90'); setMix(''); };
    p.classList.add('on');
  }

  function applyAccent(colour) {
    document.documentElement.style.setProperty('--accent', colour);
    ['--panelAccent', '--bleu', '--brand'].forEach(function (v) { document.documentElement.style.setProperty(v, colour); });
    try { localStorage.setItem('divisi.accent', colour); } catch (e) {}
  }

  function setMix(mode) {
    document.body.classList.remove('divisi-mix-wide', 'divisi-mix-narrow');
    if (mode) document.body.classList.add('divisi-mix-' + mode);
    try { localStorage.setItem('divisi.mix', mode || ''); } catch (e) {}
  }

  /* ---------- 8. zoom du piano roll seulement ---------- */
  function bindRollZoom() {
    var roll = $('#flscroll') || $('#flnotes') || $('[class*="pianoroll" i]') || $('[class*="piano" i]');
    if (!roll) return;
    var z = 1;
    roll.addEventListener('wheel', function (e) {
      if (!e.ctrlKey && !e.metaKey) return;
      e.preventDefault(); e.stopPropagation();
      z = Math.min(3, Math.max(0.5, z * (e.deltaY < 0 ? 1.12 : 0.89)));
      roll.style.setProperty('--flz', z);
      var notes = $('#flnotes');
      if (notes) notes.style.zoom = z;
      var keys = $('#flkeys');
      if (keys) keys.style.zoom = z;
      say('Zoom piano roll ' + Math.round(z * 100) + ' %');
    }, { passive: false });
  }

  /* ---------- 12. édition par double-clic sur la partition ---------- */
  function bindScore() {
    var page = $('#scpage') || $('[class*="scpage" i]');
    if (!page) return;
    page.addEventListener('dblclick', function (e) {
      if (typeof window.openArt === 'function') { window.openArt(); return; }
      var btn = $('#scadd');
      if (btn) btn.click();
    });
  }

  /* ---------- 15. gamme ---------- */
  var SCALES = {
    'Majeur': [0, 2, 4, 5, 7, 9, 11],
    'Mineur naturel': [0, 2, 3, 5, 7, 8, 10],
    'Mineur harmonique': [0, 2, 3, 5, 7, 8, 11],
    'Dorien': [0, 2, 3, 5, 7, 9, 10],
    'Mixolydien': [0, 2, 4, 5, 7, 9, 10],
    'Pentatonique majeur': [0, 2, 4, 7, 9],
    'Pentatonique mineur': [0, 3, 5, 7, 10]
  };
  var TONICS = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];

  function openScale() {
    var p = panel(), body = p.querySelector('#divisiPanelBody');
    p.querySelector('#divisiPanelTitle').textContent = 'Gamme';
    body.innerHTML =
      '<div class="row"><span>Tonique</span><select id="scTonic">' + TONICS.map(function (t, i) { return '<option value="' + i + '">' + t + '</option>'; }).join('') + '</select></div>' +
      '<div class="row"><span>Mode</span><select id="scMode">' + Object.keys(SCALES).map(function (k) { return '<option>' + k + '</option>'; }).join('') + '</select></div>' +
      '<button class="divisi-btn" id="scApply">Surligner dans le piano roll</button>' +
      '<div class="row"><span>État</span><b id="scNow">aucune</b></div>';
    body.querySelector('#scApply').onclick = function () {
      var tonic = +body.querySelector('#scTonic').value;
      var mode = body.querySelector('#scMode').value;
      var set = SCALES[mode].map(function (n) { return (tonic + n) % 12; });
      body.querySelector('#scNow').textContent = TONICS[tonic] + ' ' + mode;
      paintScale(set, tonic);
      send('scale.set', { tonic: tonic, mode: mode });
    };
    p.classList.add('on');
  }

  function paintScale(set, tonic) {
    $$('#flkeys > *, #flkeys [class*="key" i]').forEach(function (k, i) {
      var pc = (11 - (i % 12) + 12) % 12;
      k.style.background = set.indexOf(pc) >= 0 ? '#EAF3E4' : '';
      if (pc === tonic) k.style.boxShadow = 'inset 2px 0 0 #415A90';
    });
  }

  /* ---------- 16. aimant ---------- */
  function bindSnap() {
    var snapEl = $('#flsnap');
    if (snapEl && !snapEl.__divisi) {
      snapEl.__divisi = true;
      snapEl.addEventListener('click', function () {
        var on = !document.body.classList.contains('divisi-nosnap');
        document.body.classList.toggle('divisi-nosnap', on);
        say(on ? 'Aimant désactivé' : 'Aimant actif (1/16)');
      }, true);
    }
    document.addEventListener('pointerup', function (e) {
      if (document.body.classList.contains('divisi-nosnap')) return;
      var n = e.target.closest ? e.target.closest('#flnotes > *, [class*="note" i]') : null;
      if (!n) return;
      var left = parseFloat(n.style.left || '0');
      if (isNaN(left)) return;
      var step = 74 / 16;
      n.style.left = (Math.round(left / step) * step) + 'px';
    }, true);
  }

  /* ---------- arrangement : la page envoie ses notes au moteur ---------- */
  var noteTrack = {};
  var lastNotesJson = '';

  function pushNotes() {
    try {
      if (!window.DIVPR || typeof window.DIVPR.list !== 'function') return;

      var st = state();
      var selected = st.selected || 0;
      var list = window.DIVPR.list() || [];
      var out = [];

      for (var i = 0; i < list.length; i++) {
        var n = list[i];
        var key = n.p + ':' + n.t + ':' + n.d;
        if (noteTrack[key] === undefined) noteTrack[key] = selected;

        out.push({
          track: noteTrack[key],
          pitch: n.p,
          start: n.t,
          length: Math.max(0.05, n.d || 1),
          velocity: 0.8
        });
      }

      var js = JSON.stringify(out);
      if (js === lastNotesJson) return;
      lastNotesJson = js;
      send('notes.set', { notes: out });
    } catch (e) {}
  }

  setInterval(pushNotes, 700);

  /* ---------- enregistrer / exporter ---------- */
  document.addEventListener('click', function (e) {
    var b = e.target.closest ? e.target.closest('button[title]') : null;
    if (!b) return;

    var t = b.getAttribute('title') || '';

    if (t.indexOf('Exporter l') === 0 && t.indexOf('audio') > 0) {
      e.preventDefault();
      e.stopPropagation();
      send('export.wav');
    }
  }, true);

  window.__divisiToggleRecord = function () { send('record'); };

  /* ---------- démarrage ---------- */
  function boot() {
    try { css(); } catch (e) {}
    try { bindSeek(); } catch (e) {}
    try { bindTrackDouble(); } catch (e) {}
    try { masterStrip(); } catch (e) {}
    try { tools(); } catch (e) {}
    try { bindRollZoom(); } catch (e) {}
    try { bindScore(); } catch (e) {}
    try { bindSnap(); } catch (e) {}
    try {
      var a = localStorage.getItem('divisi.accent'); if (a) applyAccent(a);
      var m = localStorage.getItem('divisi.mix'); if (m) setMix(m);
    } catch (e) {}
  }

  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', boot);
  else setTimeout(boot, 80);
  window.addEventListener('load', function () { setTimeout(boot, 200); });
})();
