#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <deque>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
    #include <conio.h>
    #include <windows.h>
#else
    #include <fcntl.h>
    #include <sys/select.h>
    #include <termios.h>
    #include <unistd.h>
#endif

namespace {
constexpr int BOARD_WIDTH = 10;
constexpr int BOARD_HEIGHT = 20;
constexpr int KEY_UP = 1001;
constexpr int KEY_DOWN = 1002;
constexpr int KEY_LEFT = 1003;
constexpr int KEY_RIGHT = 1004;

using Shape = std::array<std::array<int, 4>, 4>;

// The seven standard Tetris pieces. Each piece is stored in a 4x4 matrix.
const std::array<Shape, 7> SHAPES = {{
    // I
    {{{0, 0, 0, 0},
      {1, 1, 1, 1},
      {0, 0, 0, 0},
      {0, 0, 0, 0}}},
    // J
    {{{1, 0, 0, 0},
      {1, 1, 1, 0},
      {0, 0, 0, 0},
      {0, 0, 0, 0}}},
    // L
    {{{0, 0, 1, 0},
      {1, 1, 1, 0},
      {0, 0, 0, 0},
      {0, 0, 0, 0}}},
    // O
    {{{0, 1, 1, 0},
      {0, 1, 1, 0},
      {0, 0, 0, 0},
      {0, 0, 0, 0}}},
    // S
    {{{0, 1, 1, 0},
      {1, 1, 0, 0},
      {0, 0, 0, 0},
      {0, 0, 0, 0}}},
    // T
    {{{0, 1, 0, 0},
      {1, 1, 1, 0},
      {0, 0, 0, 0},
      {0, 0, 0, 0}}},
    // Z
    {{{1, 1, 0, 0},
      {0, 1, 1, 0},
      {0, 0, 0, 0},
      {0, 0, 0, 0}}}
}};

const std::array<const char*, 7> COLORS = {{
    "\x1b[96m", // I - cyan
    "\x1b[94m", // J - blue
    "\x1b[93m", // L - yellow
    "\x1b[97m", // O - white
    "\x1b[92m", // S - green
    "\x1b[95m", // T - magenta
    "\x1b[91m"  // Z - red
}};
constexpr const char* RESET_COLOR = "\x1b[0m";

struct Piece {
    int type = 0;
    int x = 3;
    int y = -1;
    Shape shape{};
};

Shape rotateClockwise(const Shape& source) {
    Shape result{};
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) {
            result[col][3 - row] = source[row][col];
        }
    }
    return result;
}

Shape rotateCounterClockwise(const Shape& source) {
    Shape result{};
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) {
            result[3 - col][row] = source[row][col];
        }
    }
    return result;
}

std::string blockFor(int value) {
    if (value == -1) {
        return "\x1b[90m::" + std::string(RESET_COLOR); // ghost piece
    }
    if (value <= 0) {
        return "  ";
    }
    return std::string(COLORS[static_cast<std::size_t>(value - 1)]) + "[]" + RESET_COLOR;
}

void drawMiniPiece(std::ostringstream& out, int type, int row) {
    if (type < 0) {
        out << "        ";
        return;
    }
    const Shape& shape = SHAPES[static_cast<std::size_t>(type)];
    for (int col = 0; col < 4; ++col) {
        out << (shape[row][col] ? blockFor(type + 1) : "  ");
    }
}

class Terminal {
public:
    Terminal() {
#ifdef _WIN32
        outputHandle_ = GetStdHandle(STD_OUTPUT_HANDLE);
        if (outputHandle_ != INVALID_HANDLE_VALUE && outputHandle_ != nullptr) {
            GetConsoleMode(outputHandle_, &oldOutputMode_);
            const DWORD newMode = oldOutputMode_ | ENABLE_VIRTUAL_TERMINAL_PROCESSING;
            SetConsoleMode(outputHandle_, newMode);
        }
        SetConsoleTitleA("Tetris - C++17");
#else
        if (tcgetattr(STDIN_FILENO, &oldTermios_) == 0) {
            termios raw = oldTermios_;
            raw.c_lflag &= static_cast<unsigned long>(~(ECHO | ICANON | ISIG));
            raw.c_iflag &= static_cast<unsigned long>(~(IXON | ICRNL));
            raw.c_cc[VMIN] = 0;
            raw.c_cc[VTIME] = 0;
            tcsetattr(STDIN_FILENO, TCSANOW, &raw);
            terminalConfigured_ = true;
        }
        oldInputFlags_ = fcntl(STDIN_FILENO, F_GETFL, 0);
        if (oldInputFlags_ >= 0) {
            fcntl(STDIN_FILENO, F_SETFL, oldInputFlags_ | O_NONBLOCK);
        }
#endif
        std::cout << "\x1b[2J\x1b[?25l\x1b[H" << std::flush;
    }

    ~Terminal() {
        std::cout << RESET_COLOR << "\x1b[?25h\x1b[0m\n" << std::flush;
#ifdef _WIN32
        if (outputHandle_ != INVALID_HANDLE_VALUE && outputHandle_ != nullptr) {
            SetConsoleMode(outputHandle_, oldOutputMode_);
        }
#else
        if (terminalConfigured_) {
            tcsetattr(STDIN_FILENO, TCSANOW, &oldTermios_);
        }
        if (oldInputFlags_ >= 0) {
            fcntl(STDIN_FILENO, F_SETFL, oldInputFlags_);
        }
#endif
    }

    int pollKey() {
#ifdef _WIN32
        if (!_kbhit()) {
            return -1;
        }
        int ch = _getch();
        if (ch == 0 || ch == 224) {
            const int code = _getch();
            switch (code) {
                case 72: return KEY_UP;
                case 80: return KEY_DOWN;
                case 75: return KEY_LEFT;
                case 77: return KEY_RIGHT;
                default: return -1;
            }
        }
        return ch;
#else
        unsigned char ch = 0;
        const ssize_t count = ::read(STDIN_FILENO, &ch, 1);
        if (count <= 0) {
            return -1;
        }
        if (ch == 27) {
            // Read an ANSI arrow sequence, if one follows ESC.
            fd_set set;
            FD_ZERO(&set);
            FD_SET(STDIN_FILENO, &set);
            timeval timeout{0, 15000};
            if (select(STDIN_FILENO + 1, &set, nullptr, nullptr, &timeout) <= 0) {
                return 27;
            }
            unsigned char second = 0;
            if (::read(STDIN_FILENO, &second, 1) != 1 || second != '[') {
                return 27;
            }
            unsigned char third = 0;
            if (::read(STDIN_FILENO, &third, 1) != 1) {
                return 27;
            }
            switch (third) {
                case 'A': return KEY_UP;
                case 'B': return KEY_DOWN;
                case 'D': return KEY_LEFT;
                case 'C': return KEY_RIGHT;
                default: return 27;
            }
        }
        return static_cast<int>(ch);
#endif
    }

private:
#ifdef _WIN32
    HANDLE outputHandle_ = INVALID_HANDLE_VALUE;
    DWORD oldOutputMode_ = 0;
#else
    termios oldTermios_{};
    int oldInputFlags_ = -1;
    bool terminalConfigured_ = false;
#endif
};

class Game {
public:
    Game() : rng_(std::random_device{}()) {
        reset();
    }

    void reset() {
        for (auto& row : board_) {
            row.fill(0);
        }
        score_ = 0;
        lines_ = 0;
        level_ = 1;
        paused_ = false;
        gameOver_ = false;
        holdUsed_ = false;
        heldType_ = -1;
        bag_.clear();
        next_.clear();
        fillQueue();
        spawnNext();
    }

    bool isPaused() const { return paused_; }
    bool isGameOver() const { return gameOver_; }
    int score() const { return score_; }
    int lines() const { return lines_; }
    int level() const { return level_; }
    int heldType() const { return heldType_; }
    int nextType(std::size_t index) const {
        return index < next_.size() ? next_[index] : -1;
    }

    void togglePause() {
        if (!gameOver_) {
            paused_ = !paused_;
        }
    }

    void moveHorizontal(int dx) {
        if (paused_ || gameOver_) return;
        Piece candidate = current_;
        candidate.x += dx;
        if (!collides(candidate)) {
            current_ = candidate;
        }
    }

    void softDrop() {
        if (paused_ || gameOver_) return;
        Piece candidate = current_;
        ++candidate.y;
        if (!collides(candidate)) {
            current_ = candidate;
            ++score_;
        } else {
            lockCurrentPiece();
        }
    }

    void hardDrop() {
        if (paused_ || gameOver_) return;
        int distance = 0;
        while (true) {
            Piece candidate = current_;
            ++candidate.y;
            if (collides(candidate)) break;
            current_ = candidate;
            ++distance;
        }
        score_ += distance * 2;
        lockCurrentPiece();
    }

    void rotate(bool clockwise) {
        if (paused_ || gameOver_) return;
        const Shape rotated = clockwise
            ? rotateClockwise(current_.shape)
            : rotateCounterClockwise(current_.shape);

        // Small horizontal/vertical kicks keep rotations possible near walls.
        const std::array<std::pair<int, int>, 10> kicks = {{
            {0, 0}, {-1, 0}, {1, 0}, {-2, 0}, {2, 0},
            {0, -1}, {-1, -1}, {1, -1}, {0, 1}, {0, 2}
        }};
        for (const auto& kick : kicks) {
            Piece candidate = current_;
            candidate.shape = rotated;
            candidate.x += kick.first;
            candidate.y += kick.second;
            if (!collides(candidate)) {
                current_ = candidate;
                return;
            }
        }
    }

    void hold() {
        if (paused_ || gameOver_ || holdUsed_) return;
        const int oldType = current_.type;
        if (heldType_ == -1) {
            heldType_ = oldType;
            spawnNext();
        } else {
            const int swapType = heldType_;
            heldType_ = oldType;
            spawnPiece(swapType);
        }
        holdUsed_ = true;
    }

    void updateGravity() {
        if (paused_ || gameOver_) return;
        Piece candidate = current_;
        ++candidate.y;
        if (!collides(candidate)) {
            current_ = candidate;
        } else {
            lockCurrentPiece();
        }
    }

    int gravityMilliseconds() const {
        // Faster fall at higher levels, with a reasonable minimum interval.
        return std::max(80, 800 - (level_ - 1) * 65);
    }

    std::string render(int highScore) const {
        std::ostringstream out;
        std::array<std::array<int, BOARD_WIDTH>, BOARD_HEIGHT> view = board_;

        Piece ghost = current_;
        while (true) {
            Piece candidate = ghost;
            ++candidate.y;
            if (collides(candidate)) break;
            ghost = candidate;
        }

        for (int row = 0; row < 4; ++row) {
            for (int col = 0; col < 4; ++col) {
                if (!ghost.shape[row][col]) continue;
                const int x = ghost.x + col;
                const int y = ghost.y + row;
                if (y >= 0 && y < BOARD_HEIGHT && x >= 0 && x < BOARD_WIDTH && view[y][x] == 0) {
                    view[y][x] = -1;
                }
            }
        }
        for (int row = 0; row < 4; ++row) {
            for (int col = 0; col < 4; ++col) {
                if (!current_.shape[row][col]) continue;
                const int x = current_.x + col;
                const int y = current_.y + row;
                if (y >= 0 && y < BOARD_HEIGHT && x >= 0 && x < BOARD_WIDTH) {
                    view[y][x] = current_.type + 1;
                }
            }
        }

        out << "  +--------------------+       T E T R I S\n";
        for (int row = 0; row < BOARD_HEIGHT; ++row) {
            out << "  |";
            for (int col = 0; col < BOARD_WIDTH; ++col) {
                out << blockFor(view[row][col]);
            }
            out << "|    " << sidePanel(row, highScore) << '\n';
        }
        out << "  +--------------------+\n";
        out << "\n  Move: A/D or Arrow keys   Rotate: W / Up / X   Counter-rotate: Z"
               "\n  Soft drop: S / Down    Hard drop: Space    Hold: C"
               "\n  Pause: P    Quit: Q\n";

        if (paused_) {
            out << "\n                  [1;33m*** PAUSED - press P to resume ***[0m\n";
        }
        if (gameOver_) {
            out << "\n            [1;31m           G A M E   O V E R           [0m\n";
            out << "                 Press R to play again\n";
        }
        return out.str();
    }

private:
    using Board = std::array<std::array<int, BOARD_WIDTH>, BOARD_HEIGHT>;
    Board board_{};
    Piece current_{};
    std::deque<int> bag_;
    std::deque<int> next_;
    std::mt19937 rng_;
    int heldType_ = -1;
    bool holdUsed_ = false;
    bool paused_ = false;
    bool gameOver_ = false;
    int score_ = 0;
    int lines_ = 0;
    int level_ = 1;

    void fillQueue() {
        while (next_.size() < 7) {
            if (bag_.empty()) {
                std::array<int, 7> newBag{{0, 1, 2, 3, 4, 5, 6}};
                std::shuffle(newBag.begin(), newBag.end(), rng_);
                for (int type : newBag) bag_.push_back(type);
            }
            next_.push_back(bag_.front());
            bag_.pop_front();
        }
    }

    bool collides(const Piece& piece) const {
        for (int row = 0; row < 4; ++row) {
            for (int col = 0; col < 4; ++col) {
                if (!piece.shape[row][col]) continue;
                const int x = piece.x + col;
                const int y = piece.y + row;
                if (x < 0 || x >= BOARD_WIDTH || y >= BOARD_HEIGHT) {
                    return true;
                }
                if (y >= 0 && board_[y][x] != 0) {
                    return true;
                }
            }
        }
        return false;
    }

    void spawnPiece(int type) {
        current_.type = type;
        current_.shape = SHAPES[static_cast<std::size_t>(type)];
        current_.x = 3;
        current_.y = -1;
        if (collides(current_)) {
            gameOver_ = true;
        }
    }

    void spawnNext() {
        fillQueue();
        const int type = next_.front();
        next_.pop_front();
        spawnPiece(type);
        fillQueue();
    }

    void lockCurrentPiece() {
        bool aboveBoard = false;
        for (int row = 0; row < 4; ++row) {
            for (int col = 0; col < 4; ++col) {
                if (!current_.shape[row][col]) continue;
                const int x = current_.x + col;
                const int y = current_.y + row;
                if (y < 0) {
                    aboveBoard = true;
                } else if (y < BOARD_HEIGHT && x >= 0 && x < BOARD_WIDTH) {
                    board_[y][x] = current_.type + 1;
                }
            }
        }
        if (aboveBoard) {
            gameOver_ = true;
            return;
        }

        clearLines();
        holdUsed_ = false;
        spawnNext();
    }

    void clearLines() {
        int cleared = 0;
        for (int row = BOARD_HEIGHT - 1; row >= 0; --row) {
            bool full = true;
            for (int col = 0; col < BOARD_WIDTH; ++col) {
                if (board_[row][col] == 0) {
                    full = false;
                    break;
                }
            }
            if (full) {
                ++cleared;
                for (int moveRow = row; moveRow > 0; --moveRow) {
                    board_[moveRow] = board_[moveRow - 1];
                }
                board_[0].fill(0);
                ++row; // Check this row again after shifting the board down.
            }
        }

        if (cleared > 0) {
            static constexpr std::array<int, 5> points{{0, 100, 300, 500, 800}};
            score_ += points[static_cast<std::size_t>(cleared)] * level_;
            lines_ += cleared;
            level_ = lines_ / 10 + 1;
        }
    }

    std::string sidePanel(int row, int highScore) const {
        std::ostringstream side;
        switch (row) {
            case 0: side << "      [1;36mC++ EDITION[0m"; break;
            case 2: side << "Score:     " << score_; break;
            case 3: side << "High score:" << highScore; break;
            case 5: side << "Level:     " << level_; break;
            case 6: side << "Lines:     " << lines_; break;
            case 8: side << "NEXT"; break;
            case 9: case 10: case 11: case 12:
                side << "    ";
                drawMiniPiece(side, nextType(0), row - 9);
                break;
            case 14: side << "HOLD"; break;
            case 15: case 16: case 17: case 18:
                side << "    ";
                drawMiniPiece(side, heldType_, row - 15);
                break;
            case 19: side << (paused_ ? "Paused" : (gameOver_ ? "Game over" : "Playing")); break;
            default: break;
        }
        return side.str();
    }
};

int loadHighScore() {
    std::ifstream file("tetris_highscore.txt");
    int value = 0;
    if (file >> value && value >= 0) {
        return value;
    }
    return 0;
}

void saveHighScore(int highScore) {
    std::ofstream file("tetris_highscore.txt", std::ios::trunc);
    if (file) {
        file << highScore << '\n';
    }
}

void waitBriefly() {
#ifdef _WIN32
    Sleep(8);
#else
    std::this_thread::sleep_for(std::chrono::milliseconds(8));
#endif
}

} // namespace

int main() {
    Terminal terminal;
    Game game;
    int highScore = loadHighScore();
    bool running = true;
    auto lastGravity = std::chrono::steady_clock::now();
    auto lastRender = std::chrono::steady_clock::now();

    while (running) {
        int key = -1;
        while ((key = terminal.pollKey()) != -1) {
            if (key == 'q' || key == 'Q') {
                running = false;
                break;
            }

            if (game.isGameOver()) {
                if (key == 'r' || key == 'R') {
                    game.reset();
                    lastGravity = std::chrono::steady_clock::now();
                }
                continue;
            }

            if (key == 'p' || key == 'P') {
                game.togglePause();
                lastGravity = std::chrono::steady_clock::now();
                continue;
            }

            if (game.isPaused()) {
                continue;
            }

            switch (key) {
                case 'a': case 'A': case KEY_LEFT:
                    game.moveHorizontal(-1);
                    break;
                case 'd': case 'D': case KEY_RIGHT:
                    game.moveHorizontal(1);
                    break;
                case 's': case 'S': case KEY_DOWN:
                    game.softDrop();
                    lastGravity = std::chrono::steady_clock::now();
                    break;
                case 'w': case 'W': case KEY_UP: case 'x': case 'X':
                    game.rotate(true);
                    break;
                case 'z': case 'Z':
                    game.rotate(false);
                    break;
                case ' ':
                    game.hardDrop();
                    lastGravity = std::chrono::steady_clock::now();
                    break;
                case 'c': case 'C':
                    game.hold();
                    lastGravity = std::chrono::steady_clock::now();
                    break;
                default:
                    break;
            }
        }

        const auto now = std::chrono::steady_clock::now();
        if (running && !game.isPaused() && !game.isGameOver() &&
            now - lastGravity >= std::chrono::milliseconds(game.gravityMilliseconds())) {
            game.updateGravity();
            lastGravity = now;
        }

        if (game.score() > highScore) {
            highScore = game.score();
            saveHighScore(highScore);
        }

        if (now - lastRender >= std::chrono::milliseconds(40)) {
            std::cout << "\x1b[H" << game.render(highScore) << "\x1b[J" << std::flush;
            lastRender = now;
        }
        waitBriefly();
    }

    return 0;
}
