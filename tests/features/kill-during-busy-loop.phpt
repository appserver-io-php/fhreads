--TEST--
kill() stops a busy loop
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class T extends Thread {
    public $ready;
    public $kind;

    public function __construct($kind) {
        $this->kind = $kind;
    }

    public function run() {
        sync_set($this, 'ready');
        switch ($this->kind) {
            case 'empty':
                while (true);
            case 'calls':
                while (true) strlen(str_repeat('x', 100));
            case 'finally':
                while (true) {
                    try {
                        usleep(1);
                    } finally {
                        $x = 1;
                    }
                }
            case 'members':
                while (true) $this->n = ($this['n'] ?? 0) + 1;
        }
    }
}
foreach (['empty', 'calls', 'finally', 'members'] as $kind) {
    $t = new T($kind);
    $t->start();
    sync_wait($t, 'ready');
    $t->kill();
    $t->join();
    echo $kind, ' ';
    var_dump($t->isTerminated());
}
$t['after'] = 1;
var_dump($t['after']);
?>
--EXPECT--
empty bool(true)
calls bool(true)
finally bool(true)
members bool(true)
int(1)
