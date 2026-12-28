<?php
/* new + start() + join() of a thread that does nothing; run it with OPcache on and
 * off. The second part inherits 500 user classes (parallel, Swoole: load them). */
require __DIR__ . '/lib.php';

$suffix = ini_get('opcache.enable_cli') ? '_opcache' : '_noopcache';

function start_join(int $n, ?string $bootstrap = null): void {
	if (impl('parallel')) {
		for ($i = 0; $i < $n; $i++) {
			$r = $bootstrap ? new parallel\Runtime($bootstrap) : new parallel\Runtime;
			$r->run(static function () {});
			$r->close();
		}
		return;
	}
	if (impl('swoole')) {
		$bootstrap ??= __DIR__ . '/adapter/empty.php';
		for ($i = 0; $i < $n; $i++) (new Swoole\Thread($bootstrap))->join();
		return;
	}
	for ($i = 0; $i < $n; $i++) { $t = new BThread; b_start($t); $t->join(); }
}

function class_file(): string {
	$code = "<?php\n";
	for ($i = 0; $i < 500; $i++) {
		$code .= "class Gen$i" . ($i % 5 ? ' extends Gen' . ($i - $i % 5) : '') . " {\n"
			. "\tconst NAME_$i = 'gen$i'; public static \$count$i = 0; protected array \$data$i = ['a' => 1, 'b' => [1, 2]];\n";
		for ($m = 0; $m < 5; $m++) {
			$code .= "\tpublic function method{$i}_$m(int \$a, ?string \$b = null): string {\n"
				. "\t\tstatic \$calls = 0;\n\t\tif (\$a > $m) { \$this->data{$i}[\$b] = \$a; self::\$count$i++; }\n"
				. "\t\tforeach (\$this->data$i as \$k => \$v) { \$b .= \$k . strlen((string) \$a) . ++\$calls; }\n\t\treturn \$b . self::NAME_$i;\n\t}\n";
		}
		$code .= "}\n";
	}
	$file = sys_get_temp_dir() . '/fhreads-bench-' . md5($code) . '.php';
	if (!is_file($file)) {
		file_put_contents($file . getmypid(), $code) && rename($file . getmypid(), $file);
		touch($file, time() - 60); /* or OPcache would not cache it yet */
	}
	return $file;
}

bench_ns('start_join' . $suffix, 'start_join');
$file = class_file();
require $file;
bench_ns('start_join_500_classes' . $suffix, fn($n) => start_join($n, $file));
