<?php
require __DIR__ . '/lib.php';
if (impl('parallel')) return;

if (impl('swoole')) {
	$m = new Swoole\Thread\Map(['child' => ['int' => 1]]);
	bench_ns('nested_read', function ($n) use ($m) {
		for ($i = 0; $i < $n; $i++) {
			$x = $m['child']['int']; $x = $m['child']['int']; $x = $m['child']['int']; $x = $m['child']['int']; $x = $m['child']['int'];
		}
	}, 5);
	return;
}
$child = new BShared;
$o = new BShared;
$o->child = $child;
bench_ns('nested_read', function ($n) use ($o) {
	for ($i = 0; $i < $n; $i++) {
		$x = $o->child->int; $x = $o->child->int; $x = $o->child->int; $x = $o->child->int; $x = $o->child->int;
	}
}, 5);
