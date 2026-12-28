--TEST--
The value of an assignment has the type of the member, also in optimized code
--FILE--
<?php
class T extends Threaded {
    public int $x = 1;
    public float $f = 1.0;
    public string $s = "5";
    public function assign(string $v) { $y = $this->x = $v; return $y + 1; }
    public function compound() { $y = ($this->x += 1.5); return $y + 1; }
    public function float() { $y = $this->f = 3; return $y + 1.0; }
    public function floatCompound() { $y = ($this->f += 1); return $y * 2.0; }
    public function string() { $y = ++$this->s; return strlen($y) . $y; }
}
$t = new T;
for ($i = 0; $i < 3; $i++) {
    $t->s = "5";
    $t->f = 1.0;
    var_dump($t->assign("7"), @$t->compound(), $t->float(), $t->floatCompound(), $t->string());
}
?>
--EXPECT--
int(8)
int(9)
float(4)
float(8)
string(2) "16"
int(8)
int(9)
float(4)
float(8)
string(2) "16"
int(8)
int(9)
float(4)
float(8)
string(2) "16"
