/* Starts Android from the USB drive with its run.sh, through the Homebrew Channel's root service. Changes nothing on the TV. */
(function () {
  var $ = function (id) { return document.getElementById(id); };
  var LOG = '/tmp/switch-to-android.log';
  var FIND = 'for r in /tmp/usb/sd*/sd*/run.sh; do [ -f "$r" ] && [ -f "${r%/*}/start-android.sh" ] && break; r=; done; ';
  var CHECK = FIND + '[ -n "$r" ] || { echo "The USB drive with Android is not plugged in."; exit 3; }; sh "$r" check 2>&1';
  // in a session of its own: starting Android ends the service that runs this
  var START = FIND + '[ -n "$r" ] || exit 3; S=$(command -v setsid); $S sh "$r" > ' + LOG + ' 2>&1 < /dev/null & exit 0';
  var bridges = [], busy = false, late;

  function root(command, done) {
    var b = new PalmServiceBridge(), over = false;
    function end(ok, text) { if (!over) { over = true; clearTimeout(t); done(ok, text); } }
    var t = setTimeout(function () { end(false, 'The Homebrew Channel does not answer.'); }, 60000);
    bridges.push(b);                                  // or it is cleaned up before the answer comes
    b.onservicecallback = function (m) {
      var a; try { a = JSON.parse(m); } catch (e) { a = {}; }
      var text = String(a.stdoutString || '').trim();
      if (a.returnValue) end(true, text);
      else end(false, text || a.errorText || 'The Homebrew Channel is missing or has no root access.');
    };
    b.call('luna://org.webosbrew.hbchannel.service/exec', JSON.stringify({ command: command }));
  }
  function show(title, text, yes, no) {
    $('title').textContent = title; $('text').textContent = text;
    $('yes').hidden = !yes; $('no').hidden = !no;
    if (yes) $('yes').textContent = yes;
    if (no) $('no').textContent = no;
    if (yes || no) $(yes ? 'yes' : 'no').focus();
  }
  function ask() {
    busy = false;
    show('Switch to Android?', 'webOS closes and Android starts from the USB drive, that takes about 2 minutes. To come back, open the webOS app in Android.', 'Start Android', 'Cancel');
  }
  function failed(text) { busy = false; clearTimeout(late); show('Android did not start', text.split('\n').slice(-4).join('\n'), 'Try again', 'Close'); }
  function start() {
    if (busy) return;
    busy = true;
    show('Checking the USB drive', 'This takes a few seconds.');
    root(CHECK, function (ok, text) {
      if (!ok) return failed(text);
      show('Starting Android', 'The screen now stays black for about a minute, as if the TV was off.\nDon\'t press the power button and leave the USB drive plugged in.');
      root(START, function (ok, text) {
        if (!ok) return failed(text);
        // still here after this long: something went wrong, say what
        late = setTimeout(function () { root('tail -n 4 ' + LOG, function (ok, t) { failed(t || 'No reason given.'); }); }, 100000);
      });
    });
  }
  function close() { if (!busy) window.close(); }

  $('yes').onclick = start;
  $('no').onclick = close;
  document.addEventListener('keydown', function (e) {
    if (e.keyCode === 37 && !$('yes').hidden) $('yes').focus();
    else if (e.keyCode === 39 && !$('no').hidden) $('no').focus();
    else if (e.keyCode === 461) { e.preventDefault(); close(); }
  });
  document.addEventListener('webOSRelaunch', function () { if (!busy) ask(); });
  ask();
})();
