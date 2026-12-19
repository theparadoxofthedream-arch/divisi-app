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
