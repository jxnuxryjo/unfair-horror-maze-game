#include "raylib.h"
#include "raymath.h"
#include <fstream>
#include <string>
#include <vector>
#include <cstdlib>
#include <ctime>
#include <cmath>

const int SCREEN_W = 960;
const int SCREEN_H = 720;
const int RENDER_W = 320;
const int RENDER_H = 240;

const int MAP_SIZE = 17; // Odd dimensions required for recursive backtracker maze
int worldMap[MAP_SIZE][MAP_SIZE];

struct Zombie {
    Vector3 pos;
    int hp;
    bool alive;
    float hurtTimer;
    float groanTimer;
};

struct SoundBank {
    Sound gunshot;
    Sound emptyClick;
    Sound pickup;
    Sound heartbeat;
    Sound zombieGroan;
    Sound jumpscare;
};

void DropMetaFile(const std::string& filename, const std::string& content) {
    std::ofstream file(filename);
    if (file.is_open()) {
        file << content;
        file.close();
    }
}

// --- PROCEDURAL AUDIO SYNTHESIS ---
Sound CreateProceduralSound(int type) {
    int sampleRate = 22050;
    float duration = 0.25f;
    if (type == 0) duration = 0.28f;      // Gunshot
    else if (type == 1) duration = 0.06f; // Empty click
    else if (type == 2) duration = 0.18f; // Pickup chime
    else if (type == 3) duration = 0.16f; // Heartbeat thump
    else if (type == 4) duration = 0.55f; // Zombie groan
    else if (type == 5) duration = 0.85f; // Jumpscare screech

    int frameCount = (int)(sampleRate * duration);
    short* data = (short*)MemAlloc(frameCount * sizeof(short));

    for (int i = 0; i < frameCount; i++) {
        float t = (float)i / sampleRate;
        float progress = (float)i / frameCount;
        float sample = 0.0f;

        if (type == 0) {
            // Gunshot: decaying white noise + low punch
            float noise = ((float)GetRandomValue(-1000, 1000) / 1000.0f);
            float thump = sinf(2.0f * PI * (120.0f * (1.0f - progress)) * t);
            sample = (noise * 0.7f + thump * 0.6f) * powf(1.0f - progress, 2.2f);
        } else if (type == 1) {
            // Metallic click
            sample = sinf(2.0f * PI * 1800.0f * t) * (1.0f - progress) * 0.4f;
        } else if (type == 2) {
            // Pickup two-tone beep
            float freq = (progress < 0.5f) ? 520.0f : 780.0f;
            sample = sinf(2.0f * PI * freq * t) * 0.35f * (1.0f - progress * 0.5f);
        } else if (type == 3) {
            // Low heartbeat thump
            float env = sinf(PI * progress);
            sample = sinf(2.0f * PI * 52.0f * t) * env * 0.85f;
        } else if (type == 4) {
            // Sawtooth low growl
            float freq = 68.0f + sinf(t * 14.0f) * 8.0f;
            float saw = 2.0f * (t * freq - floorf(0.5f + t * freq));
            sample = saw * sinf(PI * progress) * 0.35f;
        } else if (type == 5) {
            // Harsh dissonant screech + noise
            float noise = ((float)GetRandomValue(-1000, 1000) / 1000.0f);
            float screech = sinf(2.0f * PI * 640.0f * t) + sinf(2.0f * PI * 695.0f * t);
            sample = (screech * 0.35f + noise * 0.45f) * (1.0f - progress * 0.4f);
        }

        sample = Clamp(sample, -1.0f, 1.0f);
        data[i] = (short)(sample * 32000.0f);
    }

    Wave wave = { 0 };
    wave.frameCount = frameCount;
    wave.sampleRate = sampleRate;
    wave.sampleSize = 16;
    wave.channels = 1;
    wave.data = data;

    Sound snd = LoadSoundFromWave(wave);
    UnloadWave(wave);
    return snd;
}

// --- PROCEDURAL MAZE GENERATOR ---
void CarveMaze(int cx, int cz) {
    int dirs[4][2] = { {0, -2}, {0, 2}, {-2, 0}, {2, 0} };
    // Shuffle directions
    for (int i = 3; i > 0; i--) {
        int j = GetRandomValue(0, i);
        int tx = dirs[i][0], tz = dirs[i][1];
        dirs[i][0] = dirs[j][0]; dirs[i][1] = dirs[j][1];
        dirs[j][0] = tx; dirs[j][1] = tz;
    }

    for (int i = 0; i < 4; i++) {
        int nx = cx + dirs[i][0];
        int nz = cz + dirs[i][1];
        if (nx > 0 && nx < MAP_SIZE - 1 && nz > 0 && nz < MAP_SIZE - 1 && worldMap[nz][nx] == 1) {
            worldMap[cz + dirs[i][1] / 2][cx + dirs[i][0] / 2] = 0;
            worldMap[nz][nx] = 0;
            CarveMaze(nx, nz);
        }
    }
}

void GenerateProceduralMaze(Vector3& pistolPos, std::vector<Zombie>& zombies) {
    for (int z = 0; z < MAP_SIZE; z++) {
        for (int x = 0; x < MAP_SIZE; x++) {
            worldMap[z][x] = 1;
        }
    }

    worldMap[1][1] = 0;
    CarveMaze(1, 1);

    // Knock down a few extra interior walls so the maze has loops for flanking
    for (int i = 0; i < 14; i++) {
        int rx = GetRandomValue(2, MAP_SIZE - 3);
        int rz = GetRandomValue(2, MAP_SIZE - 3);
        if (worldMap[rz][rx] == 1) worldMap[rz][rx] = 0;
    }

    // Collect open floor tiles away from player spawn (1,1)
    std::vector<Vector2> openTiles;
    for (int z = 1; z < MAP_SIZE - 1; z++) {
        for (int x = 1; x < MAP_SIZE - 1; x++) {
            if (worldMap[z][x] == 0 && (x + z > 5)) {
                openTiles.push_back({ (float)x, (float)z });
            }
        }
    }

    // Place Exit at the furthest open corner
    Vector2 exitTile = openTiles.back();
    worldMap[(int)exitTile.y][(int)exitTile.x] = 2;
    openTiles.pop_back();

    // Place Pistol in the first half of the maze so player can find it early
    int pIdx = GetRandomValue(0, (int)openTiles.size() / 2);
    pistolPos = { openTiles[pIdx].x + 0.5f, 0.25f, openTiles[pIdx].y + 0.5f };
    openTiles.erase(openTiles.begin() + pIdx);

    // Spawn 4 Zombies on random open tiles
    zombies.clear();
    for (int i = 0; i < 2 && !openTiles.empty(); i++) {	//2 was originally 4... testing
        int zIdx = GetRandomValue(0, (int)openTiles.size() - 1);
        zombies.push_back({
            { openTiles[zIdx].x + 0.5f, 0.45f, openTiles[zIdx].y + 0.5f },
            2, true, 0.0f, (float)GetRandomValue(1, 5)
        });
        openTiles.erase(openTiles.begin() + zIdx);
    }
}

bool CheckCollisionMap(Vector3 pos, float radius) {
    int minX = (int)floorf(pos.x - radius);
    int maxX = (int)floorf(pos.x + radius);
    int minZ = (int)floorf(pos.z - radius);
    int maxZ = (int)floorf(pos.z + radius);

    for (int z = minZ; z <= maxZ; z++) {
        for (int x = minX; x <= maxX; x++) {
            if (x < 0 || x >= MAP_SIZE || z < 0 || z >= MAP_SIZE) return true;
            if (worldMap[z][x] == 1) return true;
        }
    }
    return false;
}

bool HasLineOfSight(Vector3 start, Vector3 end) {
    Vector3 diff = Vector3Subtract(end, start);
    diff.y = 0;
    float dist = Vector3Length(diff);
    Vector3 step = Vector3Scale(Vector3Normalize(diff), 0.1f);
    Vector3 curr = start;

    for (float d = 0.0f; d < dist; d += 0.1f) {
        int gx = (int)floorf(curr.x);
        int gz = (int)floorf(curr.z);
        if (gx >= 0 && gx < MAP_SIZE && gz >= 0 && gz < MAP_SIZE) {
            if (worldMap[gz][gx] == 1) return false;
        }
        curr = Vector3Add(curr, step);
    }
    return true;
}

Texture2D GenerateEntityTexture() {
    Image img = GenImageColor(32, 32, BLANK);
    ImageDrawCircle(&img, 16, 16, 12, RAYWHITE);
    ImageDrawRectangle(&img, 10, 18, 12, 10, RAYWHITE);
    ImageDrawCircle(&img, 12, 14, 3, BLACK);
    ImageDrawCircle(&img, 20, 14, 3, BLACK);
    ImageDrawRectangle(&img, 13, 21, 6, 6, BLACK);
    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);
    return tex;
}

Texture2D GenerateZombieTexture() {
    Image img = GenImageColor(32, 48, BLANK);
    ImageDrawRectangle(&img, 10, 16, 12, 18, { 55, 70, 55, 255 });
    ImageDrawRectangle(&img, 6, 17, 4, 14, { 90, 110, 85, 255 });
    ImageDrawRectangle(&img, 22, 17, 4, 14, { 90, 110, 85, 255 });
    ImageDrawRectangle(&img, 10, 34, 5, 14, { 40, 40, 45, 255 });
    ImageDrawRectangle(&img, 17, 34, 5, 14, { 40, 40, 45, 255 });
    ImageDrawRectangle(&img, 11, 5, 10, 10, { 105, 125, 95, 255 });
    ImageDrawPixel(&img, 13, 9, RED);
    ImageDrawPixel(&img, 18, 9, RED);
    ImageDrawRectangle(&img, 14, 13, 4, 3, MAROON);
    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);
    return tex;
}

Texture2D GenerateWallTexture() {
    Image img = GenImageColor(16, 16, DARKGRAY);
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x++) {
            if ((x + y) % 4 == 0 || x == 0 || y == 0) ImageDrawPixel(&img, x, y, BLACK);
            else if ((x * y) % 5 == 0) ImageDrawPixel(&img, x, y, LIGHTGRAY);
        }
    }
    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);
    return tex;
}

void ResetGame(Camera3D& camera, Vector3& monsterPos, float& monsterStun, bool& hasPistol, int& ammo,
               Vector3& pistolPos, std::vector<Zombie>& zombies, bool& flashlightOn, float& battery,
               bool& gameOver, bool& escaped) {
    camera.position = { 1.5f, 0.5f, 1.5f };
    monsterPos = { (float)MAP_SIZE - 1.5f, 0.5f, (float)MAP_SIZE - 1.5f };
    monsterStun = 0.0f;
    hasPistol = false;
    ammo = 0;
    flashlightOn = true;
    battery = 100.0f;
    gameOver = false;
    escaped = false;
    GenerateProceduralMaze(pistolPos, zombies);
}

int main() {
    SetRandomSeed((unsigned int)time(NULL));
    InitWindow(SCREEN_W, SCREEN_H, "UNFAIR");
    InitAudioDevice();
	Music bgm = LoadMusicStream("ambient1.ogg"); // Replace with your exact filename
	bgm.looping = true;                         // Ensures the track loops seamlessly
	SetMusicVolume(bgm, 0.5f);                  // Adjust volume (0.0f to 1.0f) so SFX stay audible
	PlayMusicStream(bgm);
    SetTargetFPS(60);
    DisableCursor();

    SoundBank sfx = {
        CreateProceduralSound(0),
        CreateProceduralSound(1),
        CreateProceduralSound(2),
        CreateProceduralSound(3),
        CreateProceduralSound(4),
        CreateProceduralSound(5)
    };
	
	const std::vector<std::string> musicPool = {
    "ambient1.ogg", "ambient2.ogg"/*, "track3.ogg",
    "track4.ogg", "track5.ogg", "track6.ogg",
    "track7.ogg", "track8.ogg", "track9.ogg"*/
	};

Music currentBgm = { 0 };
bool isBgmLoaded = false;

    RenderTexture2D target = LoadRenderTexture(RENDER_W, RENDER_H);
    SetTextureFilter(target.texture, TEXTURE_FILTER_POINT);

    Texture2D entityTex = GenerateEntityTexture();
    Texture2D zombieTex = GenerateZombieTexture();
    Texture2D wallTex = GenerateWallTexture();
    Mesh cubeMesh = GenMeshCube(1.0f, 1.0f, 1.0f);
    Model wallModel = LoadModelFromMesh(cubeMesh);
    wallModel.materials[0].maps[MATERIAL_MAP_DIFFUSE].texture = wallTex;

    Camera3D camera = { 0 };
    camera.up = { 0.0f, 1.0f, 0.0f };
    camera.fovy = 65.0f;
	
	camera.projection = CAMERA_PERSPECTIVE;
	float yaw = 0.0f;
	Vector3 monsterPos;
	float monsterStun = 0.0f;
	bool hasPistol = false;
	int ammo = 0;
	Vector3 pistolPos;
	float shootCooldown = 0.0f;
	float muzzleFlashTimer = 0.0f;
	bool flashlightOn = true;
	float battery = 100.0f;
	float heartbeatTimer = 0.0f;
	std::vector<Zombie> zombies;
	bool gameOver = false;
	bool escaped = false;
	bool noteDropped = false;
	ResetGame(camera, monsterPos, monsterStun, hasPistol, ammo, pistolPos, zombies, flashlightOn, battery, gameOver, escaped);
	while (!WindowShouldClose()) {
	float dt = GetFrameTime();
	if (!gameOver && !escaped) {
	Vector2 mouseDelta = GetMouseDelta();
	yaw += mouseDelta.x * 0.003f;
	Vector3 forward = { cosf(yaw), 0.0f, sinf(yaw) };
	Vector3 right = { -sinf(yaw), 0.0f, cosf(yaw) };
	//Music Looping
	 UpdateMusicStream(bgm);
	// Toggle Flashlight
	if (IsKeyPressed(KEY_F) && battery > 0.0f) {
	flashlightOn = !flashlightOn;
	PlaySound(sfx.emptyClick);
	}
	// Battery drain
	if (flashlightOn) {
	battery -= 2.2f * dt; // ~45 seconds of light
	if (battery <= 0.0f) {
	battery = 0.0f;
	flashlightOn = false;
	}
	}
	// Player movement
	Vector3 move = { 0 };
	if (IsKeyDown(KEY_W)) move = Vector3Add(move, forward);
	if (IsKeyDown(KEY_S)) move = Vector3Subtract(move, forward);
	if (IsKeyDown(KEY_D)) move = Vector3Add(move, right);
	if (IsKeyDown(KEY_A)) move = Vector3Subtract(move, right);
	if (Vector3Length(move) > 0) {
	move = Vector3Scale(Vector3Normalize(move), 2.45f * dt);
	Vector3 nextX = { camera.position.x + move.x, camera.position.y, camera.position.z };
	if (!CheckCollisionMap(nextX, 0.25f)) camera.position.x = nextX.x;
	Vector3 nextZ = { camera.position.x, camera.position.y, camera.position.z + move.z };
	if (!CheckCollisionMap(nextZ, 0.25f)) camera.position.z = nextZ.z;
	}
	float bob = (Vector3Length(move) > 0) ? sinf((float)GetTime() * 12.0f) * 0.03f : 0.0f;
	camera.position.y = 0.5f + bob;
	camera.target = Vector3Add(camera.position, forward);
	// Pistol pickup
	if (!hasPistol && Vector3Distance(camera.position, pistolPos) < 0.75f) {
	hasPistol = true;
	ammo = 8;
	PlaySound(sfx.pickup);
	}
	// Shooting
	if (shootCooldown > 0.0f) shootCooldown -= dt;
	if (muzzleFlashTimer > 0.0f) muzzleFlashTimer -= dt;
	if (hasPistol && shootCooldown <= 0.0f && (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsKeyPressed(KEY_SPACE))) {
	if (ammo > 0) {
	ammo--;
	shootCooldown = 0.35f;
	muzzleFlashTimer = 0.09f;
	PlaySound(sfx.gunshot);
	int bestIdx = -1;
	float bestDist = 10.0f;
	for (int i = 0; i < (int)zombies.size(); i++) {
	if (!zombies[i].alive) continue;
	Vector3 toZ = Vector3Subtract(zombies[i].pos, camera.position);
	toZ.y = 0;
	float d = Vector3Length(toZ);
	if (d < bestDist && d > 0.01f) {
	float dot = Vector3DotProduct(forward, Vector3Normalize(toZ));
	if (dot > 0.94f && HasLineOfSight(camera.position, zombies[i].pos)) {
	bestDist = d;
	bestIdx = i;
	}
	}
	}
	if (bestIdx != -1) {
	zombies[bestIdx].hp--;
	zombies[bestIdx].hurtTimer = 0.15f;
	Vector3 knock = Vector3Scale(forward, 0.35f);
	Vector3 knockedPos = Vector3Add(zombies[bestIdx].pos, knock);
	if (!CheckCollisionMap(knockedPos, 0.25f)) zombies[bestIdx].pos = knockedPos;
	if (zombies[bestIdx].hp <= 0) zombies[bestIdx].alive = false;
	} else {
	Vector3 toM = Vector3Subtract(monsterPos, camera.position);
	toM.y = 0;
	float d = Vector3Length(toM);
	if (d < 8.0f && Vector3DotProduct(forward, Vector3Normalize(toM)) > 0.94f && HasLineOfSight(camera.position, monsterPos)) {
	monsterStun = 1.5f;
	}
	}
	} else {
	shootCooldown = 0.25f;
	PlaySound(sfx.emptyClick);
	}
	}
	// Update Zombies
	for (auto& z : zombies) {
	if (!z.alive) continue;
	if (z.hurtTimer > 0.0f) z.hurtTimer -= dt;
	z.groanTimer -= dt;
	Vector3 toPlayer = Vector3Subtract(camera.position, z.pos);
	toPlayer.y = 0;
	float dist = Vector3Length(toPlayer);
	if (dist < 6.5f && HasLineOfSight(z.pos, camera.position)) {
	if (z.groanTimer <= 0.0f) {
	SetSoundVolume(sfx.zombieGroan, Clamp(1.0f - (dist / 7.0f), 0.1f, 0.8f));
	PlaySound(sfx.zombieGroan);
	z.groanTimer = (float)GetRandomValue(3, 6);
	}
	Vector3 dir = Vector3Normalize(toPlayer);
	Vector3 step = Vector3Scale(dir, 1.35f * dt);
	Vector3 nextX = { z.pos.x + step.x, z.pos.y, z.pos.z };
	if (!CheckCollisionMap(nextX, 0.22f)) z.pos.x = nextX.x;
	Vector3 nextZ = { z.pos.x, z.pos.y, z.pos.z + step.z };
	if (!CheckCollisionMap(nextZ, 0.22f)) z.pos.z = nextZ.z;
	}
	if (dist < 0.55f) {
	gameOver = true;
	PlaySound(sfx.jumpscare);
	DropMetaFile("AAAAAAAH.txt", "RAAAAWR I AM TOTALLY A DANGEROUS COMPUTER VIRUS AND IM DELETING YOUR APPDATA FOLDER RIGHT NOW!!!!1!");
	}
	}
	// Update Main Entity & Dynamic Heartbeat
	float monsterDist = Vector3Distance(camera.position, monsterPos);
	if (monsterDist < 10.0f) {
	heartbeatTimer -= dt;
	if (heartbeatTimer <= 0.0f) {
	SetSoundVolume(sfx.heartbeat, Clamp(1.0f - (monsterDist / 10.0f), 0.15f, 1.0f));
	PlaySound(sfx.heartbeat);
	heartbeatTimer = Clamp(monsterDist * 0.11f, 0.28f, 1.1f);
	}
	}
	if (monsterStun > 0.0f) {
	monsterStun -= dt;
	} else {
	Vector3 toPlayer = Vector3Subtract(camera.position, monsterPos);
	toPlayer.y = 0;
	if (monsterDist > 0.1f) {
	float speed = (monsterDist < 5.0f) ? 1.75f : 1.25f;
	Vector3 dir = Vector3Normalize(toPlayer);
	monsterPos = Vector3Add(monsterPos, Vector3Scale(dir, speed * dt));
	}
	if (monsterDist < 0.65f) {
	gameOver = true;
	PlaySound(sfx.jumpscare);
	DropMetaFile("lightless.txt", "YOURfLASHLIGHTSUXXbtw.");
	}
	}
	// Meta file trigger
	if (!noteDropped && camera.position.x > 8.0f && camera.position.z > 8.0f) {
	DropMetaFile("DONT_LOOK_BACK.txt", "CONSERVEfACEHUNTSINDARKwALLS.");
	noteDropped = true;
	}
	// Exit check
	if (worldMap[(int)camera.position.z][(int)camera.position.x] == 2) {
	escaped = true;
	PlaySound(sfx.pickup);
	DropMetaFile("MAZE.txt", "YA DID IT!!!1!");
	}
	} else if (IsKeyPressed(KEY_R)) {
	yaw = 0.0f;
	ResetGame(camera, monsterPos, monsterStun, hasPistol, ammo, pistolPos, zombies, flashlightOn, battery, gameOver, escaped);
	}
	// --- RENDER TO LOW-RES TEXTURE ---
	BeginTextureMode(target);
	ClearBackground(BLACK);
	if (!gameOver && !escaped) {
	// Flashlight flicker when battery < 20%
	bool beamActive = flashlightOn && (battery > 20.0f || GetRandomValue(0, 10) > 1);
	float flashBoost = (muzzleFlashTimer > 0.0f) ? 90.0f : 0.0f;
	BeginMode3D(camera);
	DrawPlane({ MAP_SIZE / 2.0f, 0.0f, MAP_SIZE / 2.0f }, { (float)MAP_SIZE, (float)MAP_SIZE }, { 14, 14, 14, 255 });
	// Walls & Exit with Flashlight Cone Lighting
	for (int z = 0; z < MAP_SIZE; z++) {
	for (int x = 0; x < MAP_SIZE; x++) {
	if (worldMap[z][x] == 1 || worldMap[z][x] == 2) {
	Vector3 tilePos = { x + 0.5f, 0.5f, z + 0.5f };
	float d = Vector3Distance(camera.position, tilePos);
	if (d > 11.0f && flashBoost == 0.0f) continue;
	Vector3 dirToTile = Vector3Normalize(Vector3Subtract(tilePos, camera.position));
	Vector3 forward = Vector3Normalize(Vector3Subtract(camera.target, camera.position));
	float coneDot = Vector3DotProduct(forward, dirToTile);
	float light = 22.0f - (d * 10.0f); // Base near-dark ambient
	if (beamActive && coneDot > 0.72f) {
	float coneIntensity = (coneDot - 0.72f) / 0.28f;
	light += (245.0f - d * 24.0f) * coneIntensity;
	}
	light += flashBoost;
	unsigned char shade = (unsigned char)Clamp(light, 6, 255);
	if (worldMap[z][x] == 1) {
	DrawModel(wallModel, tilePos, 1.0f, { shade, shade, shade, 255 });
	} else {
	DrawCube(tilePos, 0.8f, 1.0f, 0.8f, { shade, 0, 0, 255 });
	}
	}
	}
	}
	// Pistol Pickup
	if (!hasPistol) {
	float hover = sinf((float)GetTime() * 4.0f) * 0.04f;
	Vector3 pPos = { pistolPos.x, 0.25f + hover, pistolPos.z };
	DrawCube(pPos, 0.12f, 0.12f, 0.28f, LIGHTGRAY);
	DrawCube({ pPos.x, pPos.y - 0.08f, pPos.z - 0.06f }, 0.1f, 0.14f, 0.1f, DARKBROWN);
	}
	// Zombies
	for (const auto& z : zombies) {
	if (!z.alive) continue;
	Color zTint = (z.hurtTimer > 0.0f) ? RED : WHITE;
	DrawBillboard(camera, zombieTex, z.pos, 0.85f, zTint);
	}
	// Main Entity
	float jitterX = ((float)GetRandomValue(-10, 10)) * 0.004f;
	float jitterY = ((float)GetRandomValue(-10, 10)) * 0.004f;
	Vector3 renderMonsterPos = { monsterPos.x + jitterX, 0.55f + jitterY, monsterPos.z };
	Color mTint = (monsterStun > 0.0f) ? GRAY : WHITE;
	DrawBillboard(camera, entityTex, renderMonsterPos, 0.85f, mTint);
	EndMode3D();
	// Pistol Viewmodel & Crosshair
	if (hasPistol) {
	DrawPixel(RENDER_W / 2, RENDER_H / 2 - 10, RED);
	DrawPixel(RENDER_W / 2 - 3, RENDER_H / 2 - 10, WHITE);
	DrawPixel(RENDER_W / 2 + 3, RENDER_H / 2 - 10, WHITE);
	int recoilY = (shootCooldown > 0.2f) ? -14 : 0;
	int swayX = (int)(sinf((float)GetTime() * 6.0f) * 2.0f);
	int gunX = 195 + swayX;
	int gunY = 160 + recoilY;
	if (muzzleFlashTimer > 0.0f) {
	DrawCircle(gunX + 12, gunY - 6, 14, YELLOW);
	DrawCircle(gunX + 12, gunY - 6, 8, WHITE);
	}
	DrawRectangle(gunX + 6, gunY, 14, 28, DARKGRAY);
	DrawRectangle(gunX + 8, gunY + 2, 10, 24, GRAY);
	DrawRectangle(gunX + 11, gunY - 2, 4, 4, LIGHTGRAY);
	DrawRectangle(gunX + 4, gunY + 26, 18, 34, { 45, 45, 50, 255 });
	}
	// Top-left Battery Indicator
	DrawText(TextFormat("LIGHT [F]: %d%%", (int)ceilf(battery)), 8, 8, 10, (battery > 20.0f) ? LIGHTGRAY : RED);
	// Bottom HUD Banner
	float dist = Vector3Distance(camera.position, monsterPos);
	const char* status = "FACING...";
	Color statusColor = LIGHTGRAY;
	if (monsterStun > 0.0f) { status = "FACE IS STUNNED"; statusColor = YELLOW; }
	else if (dist < 2.2f) { status = "RUN!"; statusColor = RED; }
	else if (dist < 4.5f) { status = "FACING YOU"; statusColor = RED; }
	else if (dist < 7.5f) { status = "DO YOU HEAR THAT?"; statusColor = WHITE; }
	DrawRectangle(0, RENDER_H - 22, RENDER_W, 22, BLACK);
	DrawText(status, 8, RENDER_H - 16, 10, statusColor);
	if (hasPistol) {
	DrawText(TextFormat("AMMO: %d", ammo), RENDER_W - 60, RENDER_H - 16, 10, (ammo > 0) ? WHITE : RED);
	} else {
	DrawText("EMPTY", RENDER_W - 56, RENDER_H - 16, 10, GRAY);
	}
	// CRT Scanlines
	for (int y = 0; y < RENDER_H; y += 2) {
	DrawLine(0, y, RENDER_W, y, { 0, 0, 0, 70 });
	}
	} else if (gameOver) {
	DrawTexturePro(entityTex, {0,0,32,32}, {40, -20, 240, 240}, {0,0}, 0, WHITE);
	DrawText("!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!", 115, 195, 16, RED);
	DrawText("[R] AGAIN!!!", 75, 220, 10, WHITE);
	} else if (escaped) {
	DrawText("oh, you actually won...", 75, 100, 14, WHITE);
	DrawText("[R] ¿one more time?", 95, 130, 10, GRAY);
	}
	EndTextureMode();
	BeginDrawing();
	ClearBackground(BLACK);
	DrawTexturePro(
	target.texture,
	{ 0.0f, 0.0f, (float)RENDER_W, (float)-RENDER_H },
	{ 0.0f, 0.0f, (float)SCREEN_W, (float)SCREEN_H },
	{ 0.0f, 0.0f }, 0.0f, WHITE
	);
	EndDrawing();
	}
	UnloadSound(sfx.gunshot);
	UnloadSound(sfx.emptyClick);
	UnloadSound(sfx.pickup);
	UnloadSound(sfx.heartbeat);
	UnloadSound(sfx.zombieGroan);
	UnloadSound(sfx.jumpscare);
	UnloadMusicStream(bgm);
	CloseAudioDevice();
	UnloadRenderTexture(target);
	UnloadTexture(entityTex);
	UnloadTexture(zombieTex);
	UnloadTexture(wallTex);
	UnloadModel(wallModel);
	CloseWindow();
	return 0;
}
