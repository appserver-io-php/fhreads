--TEST--
Detached threads of other threads end with the script
--FILE--
<?php
$code = <<<'PHP'
class B extends Thread { public function run() { while (true) usleep(1000); } }
class A extends Thread { public function run() { $b = new B; $b->start(); $b->detach(); } }
$a = new A;
$a->start();
$a->join();
echo "end\n";
PHP;
$start = microtime(true);
$pid = pcntl_fork();
if (!$pid) {
    eval($code);
    exit;
}
pcntl_waitpid($pid, $status);
var_dump(pcntl_wexitstatus($status), microtime(true) - $start < 4);
?>
--EXTENSIONS--
pcntl
--EXPECT--
end
int(0)
bool(true)
