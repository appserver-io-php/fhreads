<?php
/* Strings that are not interned (those would not be copied by anybody). The same
 * thread writes and reads: pmmpthread then only counts references and copies when
 * another thread reads. What a string costs from thread to thread is in jobs.php. */
require __DIR__ . '/lib.php';

$short = bin2hex(random_bytes(16));
$long = [];
for ($i = 0; $i < 5; $i++) $long[] = bin2hex(random_bytes(2048));

if (impl('parallel')) {
	$s32 = new parallel\Sync($short); $s4k = new parallel\Sync($long[0]); $other = new parallel\Sync(0);
	bench_ns('string32_read', function ($n) use ($s32) {
		for ($i = 0; $i < $n; $i++) { $x = $s32->get(); $x = $s32->get(); $x = $s32->get(); $x = $s32->get(); $x = $s32->get(); }
	}, 5);
	bench_ns('string4k_read', function ($n) use ($s4k) {
		for ($i = 0; $i < $n; $i++) { $x = $s4k->get(); $x = $s4k->get(); $x = $s4k->get(); $x = $s4k->get(); $x = $s4k->get(); }
	}, 5);
	bench_ns('string4k_write', function ($n) use ($s4k, $long) {
		[$a, $b, $c, $d, $e] = $long;
		for ($i = 0; $i < $n; $i++) { $s4k->set($a); $s4k->set($b); $s4k->set($c); $s4k->set($d); $s4k->set($e); }
	}, 5);
	bench_ns('string4k_read_after_write', function ($n) use ($s4k, $other) {
		for ($i = 0; $i < $n; $i++) { $other->set($i); $x = $s4k->get(); }
	});
	return;
}
if (impl('swoole')) {
	$m = new Swoole\Thread\Map(['str32' => $short, 'str4k' => $long[0], 'other' => 0]);
	bench_ns('string32_read', function ($n) use ($m) {
		for ($i = 0; $i < $n; $i++) { $x = $m['str32']; $x = $m['str32']; $x = $m['str32']; $x = $m['str32']; $x = $m['str32']; }
	}, 5);
	bench_ns('string4k_read', function ($n) use ($m) {
		for ($i = 0; $i < $n; $i++) { $x = $m['str4k']; $x = $m['str4k']; $x = $m['str4k']; $x = $m['str4k']; $x = $m['str4k']; }
	}, 5);
	bench_ns('string4k_write', function ($n) use ($m, $long) {
		[$a, $b, $c, $d, $e] = $long;
		for ($i = 0; $i < $n; $i++) { $m['str4k'] = $a; $m['str4k'] = $b; $m['str4k'] = $c; $m['str4k'] = $d; $m['str4k'] = $e; }
	}, 5);
	bench_ns('string4k_read_after_write', function ($n) use ($m) {
		for ($i = 0; $i < $n; $i++) { $m['other'] = $i; $x = $m['str4k']; }
	});
	return;
}

$o = new BShared;
$o->str32 = $short;
$o->str4k = $long[0];
bench_ns('string32_read', function ($n) use ($o) {
	for ($i = 0; $i < $n; $i++) { $x = $o->str32; $x = $o->str32; $x = $o->str32; $x = $o->str32; $x = $o->str32; }
}, 5);
bench_ns('string4k_read', function ($n) use ($o) {
	for ($i = 0; $i < $n; $i++) { $x = $o->str4k; $x = $o->str4k; $x = $o->str4k; $x = $o->str4k; $x = $o->str4k; }
}, 5);
bench_ns('string4k_write', function ($n) use ($o, $long) {
	[$a, $b, $c, $d, $e] = $long;
	for ($i = 0; $i < $n; $i++) { $o->str4k = $a; $o->str4k = $b; $o->str4k = $c; $o->str4k = $d; $o->str4k = $e; }
}, 5);
/* One operation = write to another property + read: caches are always stale. */
bench_ns('string4k_read_after_write', function ($n) use ($o) {
	for ($i = 0; $i < $n; $i++) { $o->other = $i; $x = $o->str4k; }
});
