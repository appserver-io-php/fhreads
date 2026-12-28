<?php
/* pmmpthread and Swoole store a shared list here, so an index access is a second locked
 * read of one element, whereas the others hand out the whole array. */
require __DIR__ . '/lib.php';
if (impl('parallel')) return;

$a = range(1, 100);
if (impl('swoole')) {
	$m = new Swoole\Thread\Map(['arr' => $a, 'other' => 0]);
	bench_ns('array100_index', function ($n) use ($m) {
		for ($i = 0; $i < $n; $i++) { $x = $m['arr'][1]; $x = $m['arr'][30]; $x = $m['arr'][50]; $x = $m['arr'][70]; $x = $m['arr'][99]; }
	}, 5);
	bench_ns('array100_foreach', function ($n) use ($m) {
		for ($i = 0; $i < $n; $i++) { foreach ($m['arr']->toArray() as $x); }
	});
	bench_ns('array100_write', function ($n) use ($m, $a) {
		for ($i = 0; $i < $n; $i++) { $m['arr'] = $a; }
	});
	bench_ns('array100_read_after_write', function ($n) use ($m) {
		for ($i = 0; $i < $n; $i++) { $m['other'] = $i; $x = $m['arr'][50]; }
	});
	return;
}
$o = new BShared;
$o->arr = b_array($a);
bench_ns('array100_index', function ($n) use ($o) {
	for ($i = 0; $i < $n; $i++) { $x = $o->arr[1]; $x = $o->arr[30]; $x = $o->arr[50]; $x = $o->arr[70]; $x = $o->arr[99]; }
}, 5);
bench_ns('array100_foreach', function ($n) use ($o) {
	for ($i = 0; $i < $n; $i++) { foreach ($o->arr as $x); }
});
bench_ns('array100_write', function ($n) use ($o, $a) {
	for ($i = 0; $i < $n; $i++) { $o->arr = b_array($a); }
});
bench_ns('array100_read_after_write', function ($n) use ($o) {
	for ($i = 0; $i < $n; $i++) { $o->other = $i; $x = $o->arr[50]; }
});
