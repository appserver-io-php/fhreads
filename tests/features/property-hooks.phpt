--TEST--
Property hooks in subclasses, used from two threads
--FILE--
<?php
class T extends Thread {
    public string $backed = 'initial' {
        get => strtoupper($this->backed);
        set(string $value) {
            $this->backed = trim($value);
        }
    }
    public int $celsius = 0;
    public float $fahrenheit {
        get => $this->celsius * 1.8 + 32;
        set(float $value) {
            $this->celsius = (int) round(($value - 32) / 1.8);
        }
    }

    public function run() {
        var_dump($this->backed, $this->fahrenheit);
        $this->backed = '  from thread ';
        $this->fahrenheit = 212;
    }
}

$t = new T;
var_dump($t->backed);
$t->backed = ' main ';
$t->fahrenheit = 50;
var_dump($t->celsius);
$t->start();
$t->join();
var_dump($t->backed, $t->celsius, $t->fahrenheit);
try {
    $t->backed = [];
} catch (TypeError $e) {
    echo get_class($e), "\n";
}
?>
--EXPECT--
string(7) "INITIAL"
int(10)
string(4) "MAIN"
float(50)
string(11) "FROM THREAD"
int(100)
float(212)
TypeError
