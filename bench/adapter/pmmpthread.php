<?php
use pmmp\thread\{Thread, ThreadSafe, ThreadSafeArray, Runnable, Worker, Pool};

class BShared extends ThreadSafe {
	public $int = 1; public $other = 0; public $str32; public $str4k; public $arr; public $child; public $config;
}
class BTask extends Runnable { public function run(): void {} }
class BWorker extends Worker { public function run(): void {} }
class BThread extends Thread { public function run(): void {} }
class BTimed extends Thread {
	public $r0; public $r1; public $r2;
	public function __construct(public $task, public $shared, public $begin, public $duration) {}
	public function run(): void { [$this->r0, $this->r1, $this->r2] = timed($this->task, $this->shared, $this->begin, $this->duration); }
}
/* pmmpthread cannot store plain arrays in a property, only its own array class. */
function b_array(array $a): mixed { return ThreadSafeArray::fromArray($a); }
/* Results that are only handed over: PocketMine-MP serializes them as well. */
function b_result(array $a): mixed { return serialize($a); }
function b_unresult(mixed $r): array { return unserialize($r); }
function b_queue(): object { return new ThreadSafeArray; }
function b_start(Thread $t): void { $t->start(Thread::INHERIT_ALL); }
function b_pool(int $size): object { return new Pool($size, BWorker::class); }

function spawn(array $tasks, mixed $shared, int $start, int $duration): array {
	$threads = [];
	foreach ($tasks as $task) { $t = $threads[] = new BTimed($task, $shared, $start, $duration); b_start($t); }
	return array_map(function ($t) { $t->join(); return [$t->r0, $t->r1, $t->r2]; }, $threads);
}
