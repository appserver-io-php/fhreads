--TEST--
Threads compile, cache and link the same files at the same time
--DESCRIPTION--
With OPcache, debug builds may report leaks here: a thread that loses the race
for linking a class drops its copy until the end of the request (engine,
zend_accel_inheritance_cache_add). Hence the %A.
--EXTENSIONS--
tsprobe
--FILE--
<?php
$dir = sys_get_temp_dir() . '/tsprobe' . getmypid();
mkdir($dir);
for ($i = 0; $i < 20; $i++) {
	file_put_contents("$dir/T$i.php", "<?php trait T$i { public int \$t$i = 1; function t$i() { static \$n = 0; return ++\$n; } }");
	file_put_contents("$dir/I$i.php", "<?php interface I$i { const C$i = 'c' . PHP_OS; }");
	$parent = $i ? 'extends C' . ($i - 1) : '';
	file_put_contents("$dir/C$i.php", "<?php\n#[Attribute] class C$i $parent implements I$i { use T$i; public static array \$s$i = [self::C$i => 1];
		function sum(int ...\$a): int { \$x = 0; foreach (\$a as \$v) { \$x += \$v; } return \$x + \$this->t$i(); } }\nfunction f$i(C$i \$c) { return \$c->sum(1, 2, $i); }\nreturn [$i, 'k' => ['v' => $i]];");
}
$code = <<<'PHP'
spl_autoload_register(function ($c) { require_once DIR . "/$c.php"; });
for ($i = 0; $i < 20; $i++) {
	$name = "C$i"; $o = new $name; $f = "f$i";
	for ($n = 0; $n < 100; $n++) $f($o);
	$name::${"s$i"}['x'] = $i;
	(new ReflectionClass($name))->newInstance();
}
if (function_exists('opcache_get_status')) { @opcache_get_status(); @opcache_invalidate(DIR . '/T1.php', true); }
PHP;
$code = 'const DIR = ' . var_export($dir, true) . ';' . $code;
var_dump(tsprobe_run($code, 8, 4));
array_map(unlink(...), glob("$dir/*"));
rmdir($dir);
?>
--EXPECTF--
%Aint(8)%A
