#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <cmath>
#include <vector>
#include <algorithm>
#include <random>
#include <array>

struct Vec2 {
    float x, y;
};

struct Ship {
    Vec2 pos;
    Vec2 vel;
    float angle; // radians, 0 = facing +x, -pi/2 = facing up
    float fireCooldown = 0.0f; // seconds remaining until next shot allowed
    bool alive = true;
    float respawnTimer = 0.0f;  // seconds remaining until respawn, while dead
};

struct Bullet {
    Vec2 pos;
    Vec2 vel;
    float lifeRemaining; // seconds
};

enum class AstSize { Large, Medium, Small };

struct Asteroid {
    Vec2 pos;
    Vec2 vel;
    AstSize size;
    float angle; // current rotation, radians
    float spin;  // radians per second
    int bumpSeed; // unique seed for bumpiness pattern
};

struct GameState {
    std::vector<Bullet> bullets;
    std::vector<Asteroid> asteroids;
    int score = 0;
    int lives = 3;
    bool gameOver = false;
};

constexpr int WINDOW_WIDTH = 1024;
constexpr int WINDOW_HEIGHT = 768;
constexpr float SHIP_SIZE = 20.0f;       // nose length
constexpr float SHIP_REAR_ANGLE = 2.5f;  // radians offset for rear wings
constexpr float SHIP_ROT_SPEED = 4.0f;   // radians per second
constexpr float SHIP_THRUST = 200.0f;    // acceleration units per second^2
constexpr float SHIP_DRAG = 0.6f;        // drag coefficient per second
constexpr float BULLET_SPEED = 520.0f;   // units per second
constexpr float FIRE_COOLDOWN_S = 0.18f; // seconds between shots
constexpr float BULLET_LIFE_S = 0.8f;    // seconds before a bullet expires
constexpr int ASTEROID_SIDES = 10;

// Indexed by static_cast<int>(AstSize)
constexpr std::array<float, 3> kAsteroidRadius = { 38.0f, 22.0f, 12.0f };
constexpr std::array<float, 3> kAsteroidMaxSpeed = { 90.0f, 130.0f, 180.0f };
constexpr std::array<int, 3>   kAsteroidScore = { 20, 50, 100 };
constexpr float BULLET_RADIUS = 2.0f; // for collision purposes
constexpr float SHIP_COLLISION_RADIUS = 12.0f; // for ship-asteroid collision
constexpr float RESPAWN_DELAY_S = 1.5f; // seconds before ship respawns after death

static void wrap(Vec2& p) {
	// Wrap position around the screen edges
    if (p.x < 0.0f) {
        p.x += WINDOW_WIDTH;
    }
    else if (p.x >= WINDOW_WIDTH) {
        p.x -= WINDOW_WIDTH;
    }

    if (p.y < 0.0f) {
        p.y += WINDOW_HEIGHT;
    }
    else if (p.y >= WINDOW_HEIGHT) {
        p.y -= WINDOW_HEIGHT;
    }
}

static std::mt19937& RngEngine() {
    static std::mt19937 engine(std::random_device{}());
    return engine;
}

static float randFloat(float lo, float hi) {
    std::uniform_real_distribution<float> dist(lo, hi);
    return dist(RngEngine());
}

static Asteroid makeAsteroid(Vec2 pos, AstSize size) {
    Asteroid ast;
    ast.pos = pos;
    ast.size = size;

    float maxSpeed = kAsteroidMaxSpeed[static_cast<int>(size)];
    float dir = randFloat(0.0f, 2.0f * SDL_PI_F);
    float speed = randFloat(0.0f, maxSpeed);
    ast.vel = { std::cos(dir) * speed, std::sin(dir) * speed };

    ast.angle = randFloat(0.0f, 2.0f * SDL_PI_F);
    ast.spin = randFloat(-1.5f, 1.5f);

    // Generate a unique bumpiness pattern seed for visual variety
    ast.bumpSeed = static_cast<int>(randFloat(0.0f, 10000.0f));

    return ast;
}

static Vec2 randomEdgePosition() {
    // Pick one of the four screen edges, then a random point along it.
    int edge = static_cast<int>(randFloat(0.0f, 4.0f));
    switch (edge) {
    case 0: return { randFloat(0.0f, static_cast<float>(WINDOW_WIDTH)), 0.0f };                                  // top
    case 1: return { randFloat(0.0f, static_cast<float>(WINDOW_WIDTH)), static_cast<float>(WINDOW_HEIGHT) };     // bottom
    case 2: return { 0.0f, randFloat(0.0f, static_cast<float>(WINDOW_HEIGHT)) };                                 // left
    default: return { static_cast<float>(WINDOW_WIDTH), randFloat(0.0f, static_cast<float>(WINDOW_HEIGHT)) };    // right
    }
}

static void resetShip(Ship& ship) {
    ship.pos = { WINDOW_WIDTH / 2.0f, WINDOW_HEIGHT / 2.0f };
    ship.vel = { 0.0f, 0.0f };
    ship.angle = -SDL_PI_F / 2.0f; // facing up
    ship.fireCooldown = 0.0f;
    ship.alive = true;
    ship.respawnTimer = 0.0f;
}

static void UpdateShip(Ship& ship, const bool* keys, float dt) {
    // Rotation
    if (keys[SDL_SCANCODE_A] || keys[SDL_SCANCODE_LEFT]) {
        ship.angle -= SHIP_ROT_SPEED * dt;
    }
    if (keys[SDL_SCANCODE_D] || keys[SDL_SCANCODE_RIGHT]) {
        ship.angle += SHIP_ROT_SPEED * dt;
    }

    // Thrust
    if (keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_UP]) {
        ship.vel.x += std::cos(ship.angle) * SHIP_THRUST * dt;
        ship.vel.y += std::sin(ship.angle) * SHIP_THRUST * dt;
    }

    // Drag
    ship.vel.x *= (1.0f - SHIP_DRAG * dt);
    ship.vel.y *= (1.0f - SHIP_DRAG * dt);

    // Position integration
    ship.pos.x += ship.vel.x * dt;
    ship.pos.y += ship.vel.y * dt;

    wrap(ship.pos);

    // Fire cooldown
    if (ship.fireCooldown > 0.0f) {
        ship.fireCooldown -= dt;
    }
}

static void TryFireBullet(Ship& ship, const bool* keys, std::vector<Bullet>& bullets) {
    if (!keys[SDL_SCANCODE_SPACE] || ship.fireCooldown > 0.0f) {
        return;
    }

    Bullet bullet;
    // Spawn bullet at the nose of the ship
    bullet.pos = {
        ship.pos.x + std::cos(ship.angle) * SHIP_SIZE,
        ship.pos.y + std::sin(ship.angle) * SHIP_SIZE
    };

    bullet.vel = {
        std::cos(ship.angle) * BULLET_SPEED,
        std::sin(ship.angle) * BULLET_SPEED
    };
    bullet.lifeRemaining = BULLET_LIFE_S;

    bullets.push_back(bullet);
    ship.fireCooldown = FIRE_COOLDOWN_S;
}

static void UpdateBullets(std::vector<Bullet>& bullets, float dt) {
    for (Bullet& bullet : bullets) {
        bullet.pos.x += bullet.vel.x * dt;
        bullet.pos.y += bullet.vel.y * dt;
        wrap(bullet.pos);
        bullet.lifeRemaining -= dt;
    }

    bullets.erase(
        std::remove_if(bullets.begin(), bullets.end(),
            [](const Bullet& b) { return b.lifeRemaining <= 0.0f; }),
        bullets.end()
    );
}

static void UpdateAsteroids(std::vector<Asteroid>& asteroids, float dt) {
    for (Asteroid& ast : asteroids) {
        ast.pos.x += ast.vel.x * dt;
        ast.pos.y += ast.vel.y * dt;
        wrap(ast.pos);

        ast.angle += ast.spin * dt;
    }
}

static bool circleHit(Vec2 a, float ra, Vec2 b, float rb) {
    float dx = a.x - b.x;
    float dy = a.y - b.y;
    float distSq = dx * dx + dy * dy;
    float rSum = ra + rb;
    return distSq <= rSum * rSum;
}

// Removes the asteroid at asteroidIndex, replacing it with two smaller
// asteroids at the same position (Large -> Medium, Medium -> Small), or
// nothing if it was already Small. Returns the score earned for destroying it.
static int splitAsteroid(GameState& g, size_t asteroidIndex) {
    Asteroid hit = g.asteroids[asteroidIndex];
    int scoreEarned = kAsteroidScore[static_cast<int>(hit.size)];

    g.asteroids.erase(g.asteroids.begin() + asteroidIndex);

    if (hit.size == AstSize::Large) {
        g.asteroids.push_back(makeAsteroid(hit.pos, AstSize::Medium));
        g.asteroids.push_back(makeAsteroid(hit.pos, AstSize::Medium));
    }
    else if (hit.size == AstSize::Medium) {
        g.asteroids.push_back(makeAsteroid(hit.pos, AstSize::Small));
        g.asteroids.push_back(makeAsteroid(hit.pos, AstSize::Small));
    }
    // Small asteroids just disappear - no replacement.

    return scoreEarned;
}

static void CheckCollisions(GameState& g) {
    for (Bullet& bullet : g.bullets) {
        if (bullet.lifeRemaining <= 0.0f) {
            continue; // already dead this frame, skip
        }

        for (size_t i = 0; i < g.asteroids.size(); ++i) {
            float astRadius = kAsteroidRadius[static_cast<int>(g.asteroids[i].size)];
            if (circleHit(bullet.pos, BULLET_RADIUS, g.asteroids[i].pos, astRadius)) {
                g.score += splitAsteroid(g, i);
                bullet.lifeRemaining = 0.0f;
                break; // this bullet is spent, stop checking it against other asteroids
            }
        }
    }
}

static void CheckShipCollision(GameState& g, Ship& ship) {
    if (!ship.alive) {
        return; // already dead, nothing to check
    }

    for (const Asteroid& ast : g.asteroids) {
        float astRadius = kAsteroidRadius[static_cast<int>(ast.size)];
        if (circleHit(ship.pos, SHIP_COLLISION_RADIUS, ast.pos, astRadius)) {
            ship.alive = false;
            ship.respawnTimer = RESPAWN_DELAY_S;
            g.lives--;
            if (g.lives <= 0) {
                g.gameOver = true;
            }
            break; // one hit is enough to kill the ship
        }
    }
}

static void UpdateRespawn(GameState& g, Ship& ship, float dt) {
    if (ship.alive || g.gameOver) {
        return; // nothing to respawn
    }

    ship.respawnTimer -= dt;
    if (ship.respawnTimer <= 0.0f) {
        resetShip(ship);
    }
}

static void DrawShip(SDL_Renderer* renderer, const Ship& ship) {
    // Nose point (forward direction)
    Vec2 nose{
        ship.pos.x + std::cos(ship.angle) * SHIP_SIZE,
        ship.pos.y + std::sin(ship.angle) * SHIP_SIZE
    };

    // Rear-left and rear-right points, offset from the facing angle
    Vec2 rearLeft{
        ship.pos.x + std::cos(ship.angle + SHIP_REAR_ANGLE) * SHIP_SIZE,
        ship.pos.y + std::sin(ship.angle + SHIP_REAR_ANGLE) * SHIP_SIZE
    };
    Vec2 rearRight{
        ship.pos.x + std::cos(ship.angle - SHIP_REAR_ANGLE) * SHIP_SIZE,
        ship.pos.y + std::sin(ship.angle - SHIP_REAR_ANGLE) * SHIP_SIZE
    };

    SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
    SDL_RenderLine(renderer, nose.x, nose.y, rearLeft.x, rearLeft.y);
    SDL_RenderLine(renderer, rearLeft.x, rearLeft.y, rearRight.x, rearRight.y);
    SDL_RenderLine(renderer, rearRight.x, rearRight.y, nose.x, nose.y);
}

static void DrawBullets(SDL_Renderer* renderer, const std::vector<Bullet>& bullets) {
    SDL_SetRenderDrawColor(renderer, 255, 255, 0, 255);
    for (const Bullet& bullet : bullets) {
        SDL_RenderPoint(renderer, bullet.pos.x, bullet.pos.y);
    }
}

static void DrawAsteroid(SDL_Renderer* renderer, const Asteroid& ast) {
    float radius = kAsteroidRadius[static_cast<int>(ast.size)];

    Vec2 verts[ASTEROID_SIDES];
    for (int i = 0; i < ASTEROID_SIDES; ++i) {
        // Local angle around the polygon, purely a function of vertex index -
        // deterministic per vertex, so the bumpiness never shimmers frame to frame.
        float localAng = (2.0f * SDL_PI_F * i) / ASTEROID_SIDES;

        // Use the asteroid's unique seed to vary the bumpiness pattern
        // Mix multiple sine waves with different frequencies and phases based on the seed
        float seedFloat = static_cast<float>(ast.bumpSeed);
        float phase1 = seedFloat * 0.001f;
        float phase2 = seedFloat * 0.0017f;
        float freq = 2.0f + std::fmod(seedFloat * 0.01f, 3.0f); // frequency varies between 2-5

        float bump = 0.80f + 
                     0.12f * std::sin(localAng * freq + phase1) + 
                     0.08f * std::sin(localAng * freq * 1.7f + phase2);
        float r = radius * bump;

        float worldAng = ast.angle + localAng;
        verts[i] = {
            ast.pos.x + std::cos(worldAng) * r,
            ast.pos.y + std::sin(worldAng) * r
        };
    }

    SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
    for (int i = 0; i < ASTEROID_SIDES; ++i) {
        const Vec2& a = verts[i];
        const Vec2& b = verts[(i + 1) % ASTEROID_SIDES];
        SDL_RenderLine(renderer, a.x, a.y, b.x, b.y);
    }
}

static void StartNewGame(GameState& g, Ship& ship) {
    resetShip(ship);
    g.bullets.clear();
    g.asteroids.clear();
    g.score = 0;
    g.lives = 3;
    g.gameOver = false;

    for (int i = 0; i < 4; ++i) {
        g.asteroids.push_back(makeAsteroid(randomEdgePosition(), AstSize::Large));
    }
}

int main(int argc, char* argv[]) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }

    SDL_Window* window = SDL_CreateWindow(
        "Vibe Asteroids!",
        WINDOW_WIDTH,
        WINDOW_HEIGHT,
        0
    );
    if (!window) {
        SDL_Log("SDL_CreateWindow failed: %s", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer) {
        SDL_Log("SDL_CreateRenderer failed: %s", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    Ship ship;
    GameState g;
    StartNewGame(g, ship);

    bool running = true;
    SDL_Event event;
    Uint64 lastTicksNs = SDL_GetTicksNS();

    while (running) {
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) {
                running = false;
            }
            else if (event.type == SDL_EVENT_KEY_DOWN) {
                if (event.key.key == SDLK_ESCAPE) {
                    running = false;
                }
            }
            else if (event.key.key == SDLK_R && g.gameOver) {
                StartNewGame(g, ship);
            }
        }

        Uint64 nowTicksNs = SDL_GetTicksNS();
        float dt = static_cast<float>(nowTicksNs - lastTicksNs) / 1'000'000'000.0f;
        lastTicksNs = nowTicksNs;

        const bool* keys = SDL_GetKeyboardState(nullptr);

        if (ship.alive) {
            UpdateShip(ship, keys, dt);
            TryFireBullet(ship, keys, g.bullets);
        }
        UpdateBullets(g.bullets, dt);
        UpdateAsteroids(g.asteroids, dt);
        CheckCollisions(g);
        CheckShipCollision(g, ship);
        UpdateRespawn(g, ship, dt);

		// If all asteroids are destroyed and the game is not over, spawn a new wave of 4 large asteroids.
        if (g.asteroids.empty() && !g.gameOver) {
            for (int i = 0; i < 4; ++i) {
                g.asteroids.push_back(makeAsteroid(randomEdgePosition(), AstSize::Large));
            }
        }

		// Update window title with score, lives, and game over status
        char title[128];
        if (g.gameOver) {
            SDL_snprintf(title, sizeof(title), "Vibe Asteroids - Score: %d Lives: %d GAME OVER", g.score, g.lives);
        }
        else {
            SDL_snprintf(title, sizeof(title), "Vibe Asteroids - Score: %d Lives: %d", g.score, g.lives);
        }
        SDL_SetWindowTitle(window, title);

        // Background: dark (8, 8, 16)
        SDL_SetRenderDrawColor(renderer, 8, 8, 16, 255);
        SDL_RenderClear(renderer);
       
		// if ship is alive, draw it; otherwise, don't draw it (it will respawn after a delay)
        if (ship.alive) {
            DrawShip(renderer, ship);
        }

		// Draw bullets
        DrawBullets(renderer, g.bullets);
        
		// Loop through all asteroids and draw them
        for (const Asteroid& ast : g.asteroids) {
            DrawAsteroid(renderer, ast);
        }

        SDL_RenderPresent(renderer);
    }

    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();

    return 0;
}