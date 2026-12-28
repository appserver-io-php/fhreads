--TEST--
Starting a thread leaves the signal handlers of the process alone
--SKIPIF--
<?php if (!function_exists('pcntl_signal')) die('skip pcntl required'); ?>
--FILE--
<?php
class T extends Thread { public function run() {} }
/* An ignored signal stays ignored in new processes, a handled one would kill them. */
pcntl_signal(SIGUSR1, SIG_IGN);
for ($i = 0; $i < 2; $i++) {
    $t = new T;
    $t->start();
    $t->join();
    var_dump(shell_exec('kill -USR1 $$; echo alive'));
}
?>
--EXPECT--
string(6) "alive
"
string(6) "alive
"
