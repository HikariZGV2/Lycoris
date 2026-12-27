// Lycoris Terminal — sederhana, tanpa WebAssembly
// Membaca filesystem dari data yang di-embed (file .md dari content/posts/)

(function() {
  'use strict';

  // Virtual filesystem — isi file .md dari content/posts/
  const FS_DATA = {
    "/blog.md": "Welcome to Myosotis blog.\n",
    "/ngantuk.md": "Intinya, aku ngantuk.",
    "/sleep.md": "zzzzz.",
    "/kepala.md": "Ngantuk, pengen tidur.",
    "/lagu.md": "Kalian dengerin lagu aja ya di post baru aku ini. Oh iya, aku juga lagi gak sehat, btw.",
    "/penutupan.md": "Selamat tidur untuk diriku.",
    "/cat.md": "Jujur, hari ini aku capek banget. Asli, rasanya udah lah, kayak gitu terus. Obatku cuma musikku, sama menulis blog.",
    "/Sine_spe.md": "Berisik banget ini kepala. Apa aku harus kutembak pakai shotgun, yah, biar tenang dikit? Yah, aku tahu cara beli. Aku lumayan jago menggunakan internet. Aku beli di black market, bisa sepertinya.\n\nAku capek juga. Hampir nggak ada alasan itu untuk hidup. Aku aja hidup aja dihakimin terus. Apalagi nggak hidup. Kurasa capek juga, yah, jadi manusia. Apalagi manusianya kayak aku.",
    "/Memento.md": "Udah capek. Besok aku harap tidak melihat matahari lagi. Aku... tapi aku harap semua orang memaafkan diri ku yang brengsek ini. Memento mori;",
    "/guest.md": "Halo. Aku nggak kenal siapa pun di blog ini, termasuk pemiliknya. Maaf, ya, udah nyolong masuk ke sini. Aku cuma butuh tempat buat nulis yang nggak kenal aku.",
    "/curhat.md": "Terkadang aku ngerasa nggak pernah kelihatan. Aku ada di mana-mana, tapi kayak nggak pernah beneran ada. Orang-orang ngeliatin, tapi nggak ada yang beneran ngelihat.",
    "/rahasia.md": "Aku nggak berani cerita ini ke orang yang aku kenal. Jadi, aku tulis aja di sini. Semoga pemilik blog ini nggak marah. Semoga ini nggak bikin repot siapa-siapa.",
    "/01-jujur.md": "Jujur, selama pembuatan blog ini baru pertama kalinya saya bahas tentang soal jaringan komputer. Ya, kalau ditanya alasannya, kenapa disuruh guru, lebih tepatnya satu kelas diberikan tugas berupa merangkum materi yang dipelajari tadi di sekolah. Jujur, kalau saya kemungkinan bukan merangkum materi saja. Soalnya, kemungkinan di post kali ini saya akan bahas hari ini. Dikarenakan kalau saya merangkum doang, agak kurang. Seperti kalian tahu, kalau saya di blog ini lebih ke keluh kesah dan menceritakan hiruk pikuk kehidupan saya, atau isi kepala saya yang kadang susah dia ajak kompromi sebelum tidur. Jadi saya curahkan isi hati saya dan kepala saya di blog ini. Kalau disuruh merangkum materi, kurang tepat bagi saya. Karena, kembali lagi, blog saya ini sudah dibangun dari cerita-cerita saya dan juga ada satu atau dua, sepertinya, yang mereview buku atau lagu. Okeii, mungkin saya akan menceritakan hari ini saya ngapain saja sebagai pelajar.",
    "/02-pagi.md": "Okeii, dimulai di pagi hari. Siklus itu terulang lagi. Saya bangun pagi, lalu sarapan, lalu berangkat sekolah. Saya kadang mikir siklus ini hampir mirip dengan yang diomongkan sama filsuf bernama Friedrich Nietzsche. Nietzsche dia pernah berkata, bayangkan setelah kalian mati, didatangi setan. Habis itu kalian ditawar untuk mengulangi hidup kalian lagi mulai dari bayi. Jadi kalian bakal ngerasakan kembali kebahagian, kesedihan, rasa kehilangan. Kalau kalian mengiyakan perkataan iblis itu, berarti kalian sudah mencintai takdir kalian. Kalau bisa dikatakan, amor fati. Kalau tidak, sebaliknya, kalian belum bisa menerima takdir kalian sendiri sebagai diri kalian sendiri.",
    "/03-takdir.md": "Jujur, sebagai manusia saya menerima takdir saya apa adanya, malah mencintai takdir saya sendiri. Jadi, walaupun misalkan iblis itu mendatangi saya, saya akan jawab, \"Iya, saya siap mengulangi kehidupan saya yang sangat saya cintai dan juga saya bangga menjadi diri saya.\"",
    "/04-sekolah.md": "Oh iya, saya lanjut lagi. Sesampainya di sekolah, saya duduk bersantai dulu sebelum menghadapi pelajaran pembuatan web. Kalau di jadwalnya, nama pelajarannya itu Proweb. Hari ini gurunya ada berkehalangan, jadi tidak masuk. Kami cuman diberi tugas di Classroom. Batas waktu kalau tidak salah jam 10:10 pagi. Dilanjutkan lagi mata pelajaran pilihan saya. Hmm, saya gatau ya, kalau di SMK lain ada mata pelajaran pilihan kayak gini. Di SMK lain yang pasti di sekolahan saya itu ada istilahnya \"mata pelajaran pilihan\". Kayaknya lebih enak disingkat jadi \"mapil\" deh.",
    "/05-mapil.md": "Okeii, jadi di kelas saya ini mapilnya itu dari jurusan TJKT (Teknik Jaringan Komputer dan Telekomunikasi). Materi yang kami dapatkan itu adalah Layanan Jaringan Digital. Selama proses pembelajaran seru, soalnya penyampaian guru saya cukup seru dan mudah dipahami. Seperti tadi, membahas tentang cara menghitung IP. Kalau tidak salah, kayak cara mendapatkan net, broadcast, IP awal, dan IP akhir. Jujur, saya paham cara menghitungnya. Konsepnya itu seperti di range mana IP itu berada. Dari 0-31, nah kalau range itu sudah penuh, membuat tabel baru lagi. Oh iya, guru saya menyebutnya tabel. Nah, di tabel baru itu 32-63. Yah, ditambah 32 + 32 jadi hasil 64, dikurang lagi 1. Ini khusus di prefix 27. Kalau selanjutnya juga sama. Yah, okeii.",
    "/06-dhcp.md": "Lanjut ke materi, ke materi DHCP. Sebagai user Linux, kata ini bagi saya tidak asing, soalnya. Jujur, soalnya kadang-kadang dipakai buat konek ke jaringan WiFi. Bisa juga, soalnya, cuman kalau DHCP doang gabisa terhubung. Dia harus ada pendampingnya, yaitu kalau tidak salah namanya WPA_Supplicant untuk authentikasi WiFi. Jadi, kalau pakai keduanya ini, bisa terhubung ke WiFi. Nah, kalau di Linux, DHCP punya clientnya namanya dhcpcd. Nah, saya kalau tidak ada NetworkManager di sistem saya, saya pakai dhcpcd + wpa_supplicant supaya bisa terkoneksi ke jaringan WiFi.",
    "/07-dhcp-fungsi.md": "Nah, DHCP ini untuk apa sih? Nah, DHCP digunakan untuk mengatur IP, gateway, dan juga DNS. DHCP juga bisa, soalnya, buat dynamic IP. Nah, di DHCP itu ada istilahnya namanya DORA, alias Discover, Offer, Request, Acknowledge. Nah, saya jelaskan satu per satu, apa aja sih itu:",
    "/08-dora.md": "Jadi, kalau Discover (Broadcast), itu adalah client akan mengirim pesan ke DHCP untuk mendapatkan alamat IP yang dibutuhkan. Lanjut ke Offer (Unicast). Nah, setelah client meminta IP yang diinginkan, server akan menjawab bahwa ada IP yang sesuai dengan yang diperlukan dan juga disertakan dengan netmask dan gateway. Okeii, lanjut lagi ke Request (Unicast). Nah, client akan menjawab bahwa IP yang diperlukan sesuai. Lanjut ke Acknowledge (Unicast). Server akan mengonfirmasi bahwa peminjaman IP disetujui dan resmi.",
    "/09-dns.md": "Nah, setelah materi DHCP, ada lagi nih, DNS. Nah, ini kalau kata saya tidak asing, soalnya. Ibaratnya, DNS ini merupakan singkatan dari alamat IP menjadi lebih simpel, kayak google.com dan lain-lain. Yah, kalian juga tidak mungkin hafal alamat IP yang sebanyak itu, kan ya? Nah, itu fungsinya DNS.",
    "/10-port.md": "Lanjut lagi ke Port. Nah, kalau Port ini, ibaratnya, IP itu sekolahnya dan port itu kelasnya, gitu sih intinya. Ada beberapa port utama seperti 20/21 ini buat FTP, 67/68 ini buat DHCP (Server/Client), dan 22 SSH (Secure Shell). Oh iya, port itu ada dua macam, ya? Ada TCP dan juga UDP.",
    "/11-tcp-udp.md": "Kalau TCP ini, dia orientasi koneksinya itu membutuhkan 3-way handshake. Jadi, datanya dikirim 3 kali. Biasanya, ini kalau paketnya hilang, bisa dikirim ulang lagi secara otomatis. Biasanya dipakai di HTTP/HTTPS, Email (SMTP), FTP, SSH. Nah, kalau UDP kebalikannya. Langsung, tuh, paketnya dikirim tanpa konfirmasi dulu. Kalau paket hilang, yaudah, soalnya, selamat dunia akhir. Tapi kalau kecepatannya kencang, broo. Dan juga penggunaan biasanya kayak video streaming live, game online (oh saya selipkan dikit, saya suka main game online Toram, btw), VoIP Call, dan Kueri DNS.",
    "/12-firewall.md": "Okeii, lanjut ke materi Firewall. Wah, kalau ini, soalnya, ibaratnya kayak satpam perumahan. Kalau di Firewall ada istilah Accept/Allow, DROP, dan REJECT. Nah, kalau ACCEPT itu diterima lah paketnya. Boleh masuk tanpa hambatan. Kalau DROP, paketnya dibuang tanpa diberi pemberitahuan. Kalau REJECT, ditolak lah. Intinya gituu, lah.",
    "/13-nat.md": "Lanjut ke materi NAT. Wah, kalau NAT, simplenya kayak gini. Simplenya, ngerubah IP lokal ke publik supaya bisa internetan. Jadi, IP lokalnya akan ditranslate ke IP publik. Nah, segitu sih saya tangkap waktu pembelajaran mapil ini di sekolah.",
    "/14-pulang.md": "Setelah pelajaran itu, saya bersiap-siap untuk pulang dan juga di depan sekolah saya bercengkrama dengan teman sampai saya dijemput oleh ayah saya. Sesampai di rumah, saya langsung tidur tanpa mengganti baju. Sangit lelahnya saya tadi di sekolah. Mungkin gara-gara tadi malah saya kesulitan tidur. Setelah bangun dari tidur siang, saya mandi, lalu ganti baju favorit saya yang ada gambar Snoopynya. Baju saya ini, jujur, desainnya simple, ya? Lalu saya duduk dan menulis blog ini.",
    "/15-malam.md": "Mungkin sampai situ sih kegiatan saya hari ini. Habis nulis blog ini, mungkin saya bermain game online favorit saya atau membaca buku novel saya. Sepertinya, atau bisa aja saya tidur. Mungkin saja lagi saya dengar lagu. Mungkin saja lagi. Sekali lagi, saya coding. Banyak sekali kemungkinan yang mungkin saya lakukan.",
    "/16-penutup.md": "Okeii, sampai sini saja blog saya. Btw, byee, see you next post!",
    "/01-pagi.md": "Udah cape banget aku asli, punya teman kayak gini amat. Di samping kiri aku berisik minta ampun, di samping kanan aku agak ngeselin, dan juga orang itu ngeselin banget bangke. Besok apalagi? Capek banget aku asli, malas banget. Udah lah, pagi ini bad mood, tambah lagi orangnya brengsek banget. IDK, aku juga bingung. Kayak aku mau memamer blog aku doang, soalnya kayak teman kayak emotionless gitu ya. Mau memamer doang si, hehehehe. Ya alias, mau kasih tunjuk blog aku siapa tahu tertarik untuk membaca.",
    "/02-sekolah.md": "Dan jujur sih aku mulai eneg sama pelajaran kejurusan dari sekolahan aku. Dari hari Senin sampai hari Sabtu itu sekolah di tempat aku. Malas banget aku asli. Sekolah macam apa ini? Hari Sabtu-nya masih bersekolah. Dan satu lagi, sepertinya kelas aku ini berisik banget, sialan. Asli, aku harap orang-orang di sini mati dengan mengenaskan. Jujur, aku bukan orangnya yang mendoakan hal keburukan sih, cuman aku kesal banget.",
    "/03-harapan.md": "Udah yah, aku harap satu kelas mati semuanya kecuali aku sama satu teman baik aku berinisial F. Gamau spill namanya siapa, btw. Tapi jujur kalau menerima takdir doang, gacukup di sekolah ini. Asli capek aku. Pengennya mati gantung diri di Swiss atau ga di Bandung. Impian aku simple banget, yaitu mati di kedua tempat tersebut. Dan juga aku ga peduli ada orang bilang, \"Kamu kalau bunuh diri ngerepotkan orang lain.\" Bullshit itu kata aku. Orang kayak gitu ga ngerti sama perasaan dan juga ga punya hati, jujur.",
    "/04-teman.md": "Dan juga aku agak lumayan kesal sih sama orang itu. Di tambah lagi samping kiri setan, samping kanan iblis. Asli combo maut macam apa ini ya? Aku tau sih aku orangnya sensitive banget ya. Please yall, ngertiin aku gitu. Aku kan juga manusia, btw, bukannya makhluk tanpa nama kayak udah ga dianggap manusia lagi di sini. Jujur, malas banget aku.",
    "/05-janji.md": "Apakah aku harus menggantung diri? Kutidak. Aku masih punya janji untuk menikahi seseorang dan mencabut kewarganegaraan Indonesia aku, habis itu menikah di luar negeri.",
    "/06-penutup.md": "Udah lah, capek banget. Pagi-pagi harus nulis blog kayak ginian."
  };

  let cwd = '/';

  function esc(t) {
    return t.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
  }

  function normalize(path) {
    if (path.startsWith('~')) path = '/' + path.slice(1);
    if (!path.startsWith('/')) path = cwd + '/' + path;
    const parts = path.split('/').filter(Boolean);
    const result = [];
    for (const p of parts) {
      if (p === '..') result.pop();
      else if (p && p !== '.') result.push(p);
    }
    return '/' + result.join('/');
  }

  function run(cmd) {
    const parts = cmd.trim().split(/\s+/);
    const name = parts[0];
    const args = parts.slice(1);

    printCmd(cmd);

    if (!name) return;

    switch (name) {
      case 'whoami': printOut('Mori'); break;
      case 'pwd': printOut(cwd); break;
      case 'ls': cmdLs(args); break;
      case 'cd': cmdCd(args); break;
      case 'cat': cmdCat(args); break;
      case 'echo': printOut(args.join(' ')); break;
      case 'date': printOut(new Date().toString()); break;
      case 'motto': printOut('Amor fati.'); break;
      case 'clear': document.querySelector('.term-screen').innerHTML = ''; break;
      case 'help': printOut('Tersedia: whoami, pwd, ls, cd, cat, echo, date, motto, neofetch, clear, exit, help'); break;
      case 'neofetch': printOut('Mori@LycorisRadiata\nOS: a heart that keeps going\nShell: honest'); break;
      case 'exit': printOut('Tetap semangat.'); break;
      default: printOut('zsh: command not found: ' + name); break;
    }
  }

  function cmdLs(args) {
    const names = Object.keys(FS_DATA).map(function(p) { return p.slice(1); }).sort();
    if (!args.length) { printOut(names.join('  ')); return; }
    const t = normalize(args[0]);
    if (t === '/') printOut(names.join('  '));
    else if (FS_DATA[t] !== undefined) printOut(args[0]);
    else printOut('ls: cannot access ' + args[0] + ': No such file or directory');
  }

  function cmdCd(args) {
    if (!args.length) { cwd = '/'; return; }
    const t = normalize(args[0]);
    if (t === '/') { cwd = t; }
    else printOut('cd: ' + args[0] + ': No such directory');
  }

  function cmdCat(args) {
    if (!args.length) { printOut('cat: missing operand'); return; }
    const t = normalize(args[0]);
    const content = FS_DATA[t];
    if (content === undefined) { printOut('cat: ' + args[0] + ': No such file'); return; }
    printOut(content);
  }

  function printCmd(cmd) {
    const screen = document.querySelector('.term-screen');
    if (!screen) return;
    const div = document.createElement('div');
    div.className = 'term-out';
    div.innerHTML = promptMarkup() + esc(cmd);
    screen.appendChild(div);
    screen.scrollTop = screen.scrollHeight;
  }

  function printOut(text) {
    const screen = document.querySelector('.term-screen');
    if (!screen) return;
    const div = document.createElement('div');
    div.className = 'term-out';
    div.innerHTML = esc(text);
    screen.appendChild(div);
    screen.scrollTop = screen.scrollHeight;
  }

  function promptMarkup() {
    return '[<span class="tp-user">Mori</span><span class="tp-at">@</span><span class="tp-host">LycorisRadiata</span> <span class="tp-path">' + cwd + '</span>]$ ';
  }

  function init() {
    const term = document.querySelector('.term-window');
    if (!term) return;
    const screen = term.querySelector('.term-screen');
    const input = term.querySelector('.term-input');
    if (!screen || !input) return;

    input.disabled = false;
    // klik di area terminal = fokus ke input (tanpa bikin halaman loncat)
    term.addEventListener('click', function() {
      if (!String(window.getSelection())) input.focus({ preventScroll: true });
    });

    const history = [];
    let pos = 0;
    input.addEventListener('keydown', function(e) {
      if (e.key === 'Enter') {
        e.preventDefault();
        const cmd = input.value;
        input.value = '';
        if (cmd.trim()) history.push(cmd);
        pos = history.length;
        run(cmd);
        screen.scrollTop = screen.scrollHeight;
      } else if (e.key === 'ArrowUp' || e.key === 'ArrowDown') {
        e.preventDefault();
        pos = Math.max(0, Math.min(history.length, pos + (e.key === 'ArrowUp' ? -1 : 1)));
        input.value = history[pos] || '';
      } else if (e.key === 'Tab') {
        const parts = input.value.split(' ');
        const last = parts[parts.length - 1];
        if (!last) return;
        const hit = Object.keys(FS_DATA).map(function(p) { return p.slice(1); })
          .filter(function(n) { return n.startsWith(last); });
        if (hit.length === 1) {
          e.preventDefault();
          parts[parts.length - 1] = hit[0];
          input.value = parts.join(' ');
        }
      }
    });
  }

  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', init);
  } else {
    init();
  }
})();
