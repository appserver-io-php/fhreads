--TEST--
Enum cases keep their identity in every thread
--FILE--
<?php
enum Suit: string {
    case Hearts = 'H';
    case Spades = 'S';
    const Wild = self::Spades;

    public function label(): string {
        return ucfirst(strtolower($this->name));
    }
}
enum Plain {
    case A;
    case B;
}

class T extends Thread {
    public $suit = Suit::Hearts;
    public Plain $plain = Plain::A;
    public $list;
    public $new;

    public function run() {
        var_dump($this->suit === Suit::Hearts, $this->plain === Plain::A);
        var_dump($this->list['s'] === [Suit::Wild, Plain::B]);
        var_dump(match ($this->suit) { Suit::Hearts => 'match', default => 'no match' });
        echo $this->suit->label(), "\n";
        $this->new = Suit::from('S');
        $this->plain = Plain::B;
    }
}

$t = new T;
$t->list = ['s' => [Suit::Spades, Plain::B]];
$t->start();
$t->join();
var_dump($t->new === Suit::Spades, $t->plain === Plain::B, $t->suit === Suit::Hearts);
var_dump($t->new);
?>
--EXPECT--
bool(true)
bool(true)
bool(true)
string(5) "match"
Hearts
bool(true)
bool(true)
bool(true)
enum(Suit::Spades)
