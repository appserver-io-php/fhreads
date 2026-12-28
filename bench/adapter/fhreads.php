<?php
class BShared extends Threaded {
	public $int = 1; public $other = 0; public $str32; public $str4k; public $arr; public $child; public $config;
}
class BTask extends Threaded { public function run() {} }
class BWorker extends Worker { public function run() {} }
class BThread extends Thread { public function run() {} }
class BTimed extends Thread {
	public $r0; public $r1; public $r2;
	public function __construct(public $task, public $shared, public $begin, public $duration) {}
	public function run() { [$this->r0, $this->r1, $this->r2] = timed($this->task, $this->shared, $this->begin, $this->duration); }
}
function b_array(array $a): mixed { return $a; }
function b_result(array $a): mixed { return $a; }
function b_unresult(mixed $r): array { return $r; }
function b_queue(): object { return new Threaded; }
function b_start(Thread $t): void { $t->start(PTHREADS_INHERIT_ALL); }
function b_pool(int $size): object { return new Pool($size, BWorker::class); }

function spawn(array $tasks, mixed $shared, int $start, int $duration): array {
	$threads = [];
	foreach ($tasks as $task) { $t = $threads[] = new BTimed($task, $shared, $start, $duration); b_start($t); }
	return array_map(function ($t) { $t->join(); return [$t->r0, $t->r1, $t->r2]; }, $threads);
}
