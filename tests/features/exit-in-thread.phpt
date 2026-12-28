--TEST--
exit() ends the thread only
--FILE--
<?php
class T extends Thread {
    public $argument;
    public $after = false;

    public function __construct($argument) { $this->argument = $argument; }
    public function leave() {
        exit($this->argument);
    }
    public function run() {
        register_shutdown_function(function () { echo "shutdown\n"; });
        $this->leave();
        $this->after = true;
    }
}
foreach ([0, 3, "message\n"] as $argument) {
    $t = new T($argument);
    $t->start();
    var_dump($t->join(), $t->after, $t->isRunning());
}
echo "main continues\n";
?>
--EXPECT--
shutdown
bool(true)
bool(false)
bool(false)
shutdown
bool(true)
bool(false)
bool(false)
message
shutdown
bool(true)
bool(false)
bool(false)
main continues
