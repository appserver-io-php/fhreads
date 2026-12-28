--TEST--
Threads use the standard extensions
--EXTENSIONS--
tsprobe
--FILE--
<?php
$code = <<<'PHP'
getenv('TSPROBE_X'); getenv(); $_SERVER['argv'] ?? 0; $_ENV;
foreach (['/a+/', '/^\p{L}+$/u', '/(?<x>\d+)-\1/i'] as $re) { preg_match($re, 'aaa'); preg_replace_callback($re, fn($m) => 'x', 'aaa 12-12'); }
foreach (['UTC', 'Europe/Berlin', 'America/New_York'] as $z) { $d = new DateTimeImmutable('2026-03-29 01:30', new DateTimeZone($z)); $d->modify('+1 day')->format('c T'); }
date('D, d M Y H:i:s', 0); mktime(1, 2, 3); strtotime('last monday'); localeconv(); setlocale(LC_CTYPE, 'C'); number_format(1234.5, 2);
foreach (['md5', 'sha256', 'crc32b', 'xxh3', 'murmur3a'] as $h) hash($h, 'data'); password_verify('x', password_hash('x', PASSWORD_BCRYPT, ['cost' => 4])); crypt('x', '$6$rounds=1000$salt$'); crc32('x'); md5('x'); uniqid(); random_bytes(8); mt_srand(3); mt_rand(1, 6); $l = [1, 2]; shuffle($l);
$s = stream_socket_server('tcp://127.0.0.1:0'); $c = stream_socket_client('tcp://' . stream_socket_get_name($s, false)); $a = stream_socket_accept($s); fwrite($c, "hi\n"); fgets($a); fclose($a); fclose($c); fclose($s);
$k = socket_create(AF_INET, SOCK_STREAM, SOL_TCP); socket_bind($k, '127.0.0.1'); @socket_read($k, 1); socket_strerror(socket_last_error($k)); socket_close($k);
gethostbyname('localhost'); php_uname(); sys_getloadavg(); gettimeofday(); hrtime(); getmypid(); posix_getpwuid(posix_getuid()); posix_ttyname(0);
$t = tmpfile(); fwrite($t, "a,b\n1,2\n"); rewind($t); fgetcsv($t, escape: ''); fclose($t); is_file(__FILE__); realpath('/tmp/../tmp'); clearstatcache(); scandir('/tmp'); glob('/tmp/*'); stat('/tmp');
serialize(new ArrayObject([1])); json_decode('{"a":{"b":[1,2.5]}}', true, 5); json_decode('x'); json_last_error_msg(); var_export([1.5, null], true); print_r([1], true); parse_ini_string("a=1\nb[]=2"); token_get_all('<?php echo 1;'); highlight_string('<?php 1;', true);
$u = new Uri\Rfc3986\Uri('https://example.com/a?b#c'); $u->getHost(); $w = new Uri\WhatWg\Url('https://exämple.com/'); $w->getAsciiHost();
ini_set('memory_limit', '64M'); ini_get('memory_limit'); ini_restore('memory_limit'); set_time_limit(20); @trigger_error('x'); error_get_last(); register_shutdown_function(function () {});
new SplPriorityQueue; iterator_to_array(new LimitIterator(new ArrayIterator(range(1, 9)), 2, 3)); spl_autoload_register(fn($c) => null); class_exists('Nope'); (new ReflectionFunction('strlen'))->getParameters();
@session_start(); $_SESSION['a'] = 1; @session_destroy(); $p = proc_open('true', [], $x); proc_close($p); shell_exec('true');
eval('class K' . random_int(1, PHP_INT_MAX) . ' extends ArrayObject { const A = PHP_VERSION . "x"; public $p = self::A; function f() { return $this->p; } }');
$g = []; for ($i = 0; $i < 11000; $i++) { $q = new stdClass; $q->q = $q; } gc_collect_cycles(); memory_get_usage(); gc_status(); phpversion('sockets'); extension_loaded('x'); get_loaded_extensions();
PHP;
var_dump(tsprobe_run($code, 8, 4));
?>
--EXPECT--
int(8)
