--TEST--
An exception thrown by __serialize leaves the member unchanged
--FILE--
<?php
class Refuses {
    public function __serialize(): array {
        throw new DomainException('refused');
    }
}

$t = new Threaded;
$t->member = 'old';
try {
    $t->member = new Refuses;
} catch (Throwable $e) {
    for (; $e && !$e instanceof DomainException; $e = $e->getPrevious());
    var_dump($e?->getMessage());
}
var_dump($t->member, count($t));
?>
--EXPECT--
string(7) "refused"
string(3) "old"
int(1)
