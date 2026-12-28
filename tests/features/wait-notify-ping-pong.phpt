--TEST--
Strict alternation of two threads with wait() and notify()
--FILE--
<?php
class Player extends Thread {
    public $table;
    public $me;

    public function __construct($table, $me) {
        $this->table = $table;
        $this->me = $me;
    }

    public function run() {
        for ($i = 0; $i < 1000; $i++) {
            $this->table->synchronized(function () {
                while ($this->table->turn !== $this->me) {
                    $this->table->wait();
                }
                $this->table[] = $this->me;
                $this->table->turn = 1 - $this->me;
                $this->table->notify();
            });
        }
    }
}
$table = new class extends Threaded { public $turn = 0; };
$players = [new Player($table, 0), new Player($table, 1)];
foreach ($players as $player) $player->start();
foreach ($players as $player) $player->join();
$wrong = 0;
for ($i = 0; $i < 2000; $i++) {
    $wrong += $table[$i] !== $i % 2;
}
var_dump(count($table), $wrong);
?>
--EXPECT--
int(2001)
int(0)
