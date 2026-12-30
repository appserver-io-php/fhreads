--TEST--
Memory that threads have left behind goes back to the system once they are idle
--SKIPIF--
<?php
if (!is_readable('/proc/self/smaps_rollup')) die('skip needs /proc');
if (!str_contains((string) file_get_contents('/proc/self/maps'), 'libc.so.6')) die('skip needs glibc');
if (preg_match('/__[at]san_init/', (string) file_get_contents('/proc/self/exe'))) die('skip a sanitizer replaces malloc()');
if (getenv('USE_ZEND_ALLOC') === '0' || getenv('SKIP_ASAN') || getenv('SKIP_SLOW_TESTS')) die('skip allocator is replaced, or slow');
?>
--FILE--
<?php
function resident(): float {
	preg_match('/^Anonymous:\s+(\d+)/m', file_get_contents('/proc/self/smaps_rollup'), $m);
	return $m[1] / 1024;
}

/* Many small shared values, and between them some that stay: so the free space is not at
 * the end of the heap, where free() alone would give it back. */
class Filler extends Thread {
	public function __construct(public Threaded $kept) {}
	public function run(): void {
		$own = new Threaded();
		for ($i = 0; $i < 20000; $i++) {
			$own[] = str_repeat(chr(97 + $i % 26), 1000);
			if ($i % 1000 == 0) $this->kept[] = str_repeat('k', 1000);
		}
	}
}

$kept = new Threaded();
$threads = [];
for ($i = 0; $i < 16; $i++) {
	($threads[] = new Filler($kept))->start(PTHREADS_INHERIT_NONE | PTHREADS_INHERIT_CLASSES);
}
foreach ($threads as $thread) $thread->join();
$threads = $thread = null;
$after = resident();
for ($i = 0; $i < 50 && ($idle = resident()) > 60; $i++) usleep(100000);
echo $idle <= 60 ? "returned\n" : sprintf("still %.0f MB, %.0f MB right after the threads\n", $idle, $after);
echo count($kept), "\n";
?>
--EXPECT--
returned
320
