/* Divisi — pont entre l'interface (page exacte) et le moteur natif.
   Aucun élément visuel n'est ajouté : le script ne fait que brancher les
   commandes existantes et écrire le temps / l'état de lecture. */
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
  };

  window.__divisiToast = function (message) {
    var el = document.getElementById('bktoast');
    if (!el) { console.log('[Divisi] ' + message); return; }
    el.textContent = message;
    el.classList.add('on');
    setTimeout(function () { el.classList.remove('on'); }, 2600);
  };

  /* -------- piste sélectionnée et menu instrument -------- */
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

  /* -------- démarrage -------- */
  function boot() { send('ready'); }

  if (document.readyState === 'complete' || document.readyState === 'interactive') setTimeout(boot, 60);
  else document.addEventListener('DOMContentLoaded', function () { setTimeout(boot, 60); });

  window.addEventListener('load', boot);
})();
