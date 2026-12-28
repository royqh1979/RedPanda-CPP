#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/***
 * 1. 枚举定义：设备状态与事件类型
 */

typedef enum tagDeviceState {
   dsIdle = 0,      /* 空闲 */
   dsRunning,       /* 运行中 */
   dsPaused,        /* 暂停 */
   dsError,         /* 故障 */
   dsMax
} DeviceState;

typedef enum tagEventType{
   etStateChanged = 0,  /* 状态变化 */
   etTaskDone,          /* 任务完成 */
   etErrorOccurred,     /* 发生错误 */
   etMax
} EventType;

/* 前向声明 */
struct Device;
typedef struct Device Device;

/***
 * 2. 回调函数类型定义
 */

/* 事件监听器回调：事件发生时被调用 */
typedef void (*EventListener)(Device *dev, EventType type, void *data);

/* 状态处理函数回调：每个状态对应一个处理任务 */
typedef void (*StateHandler)(Device *dev);

/***
 * 3. 结构体定义
 */

/* 事件监听器节点（链表） */
typedef struct ListenerNode {
   EventListener       callback;   /* 回调函数指针 */
   struct ListenerNode *next;      /* 链表下一个节点 */
} ListenerNode;

/* 设备结构体 */
struct Device {
   char         name[32];          /* 设备名称 */
   DeviceState  state;             /* 当前状态 */
   int          battery;           /* 电量(0-100) */
   
   /* 事件监听器链表头 */
   ListenerNode *listeners;
   
   /* 状态处理函数表：每个状态对应一个任务 */
   StateHandler state_handlers[dsMax];
};

/***
 * 4. 事件通知机制
 */

/* 注册事件监听器（回调函数入链） */
void device_add_listener(Device *dev, EventListener cb)
{
   if (!dev || !cb)
      return;
   ListenerNode *node = (ListenerNode *)malloc(sizeof(ListenerNode));
   if (!node)
      return;
   node->callback = cb;
   node->next     = dev->listeners;
   dev->listeners = node;
   printf("[系统] 已注册事件监听器 %p\n", (void *)cb);
}

/* 触发事件：遍历监听器链表并逐个回调（事件通知核心） */
static void device_notify(Device *dev, EventType type, void *data)
{
   ListenerNode *cur = dev->listeners;
   while (cur) {
      cur->callback(dev, type, data);   /* 回调调用 */
      cur = cur->next;
   }
}

/***
 * 5. 状态分发：根据状态执行不同任务
 */

/* 各状态对应的处理任务 */
static void handle_idle(Device *dev)
{
   printf("[任务] %s 处于空闲状态：进入低功耗待机，等待指令\n", dev->name);
}

static void handle_running(Device *dev)
{
   printf("[任务] %s 运行中：执行核心业务逻辑，电量消耗中\n", dev->name);
   if (dev->battery > 0)
      dev->battery -= 5;
   if (dev->battery <= 20) {
      printf("[警告] 电量低(%d%%)，触发错误事件\n", dev->battery);
      device_notify(dev, etErrorOccurred, "battery low");
   }
}

static void handle_paused(Device *dev)
{
   printf("[任务] %s 已暂停：保存现场上下文，冻结当前任务\n", dev->name);
}

static void handle_error(Device *dev)
{
   printf("[任务] %s 故障状态：执行紧急停机、记录日志、尝试自恢复\n", dev->name);
}

/* 状态切换：改变状态 → 通知事件 → 分发执行对应任务 */
void device_set_state(Device *dev, DeviceState new_state)
{
   if (!dev || new_state >= dsMax)
      return;
   if (dev->state == new_state)
      return;
   
   DeviceState old = dev->state;
   dev->state = new_state;
   
   /* ① 事件通知：状态变化时触发所有监听器 */
   device_notify(dev, etStateChanged, &old);
   
   /* ② 状态分发：调用该状态对应的处理函数 */
   StateHandler handler = dev->state_handlers[new_state];
   if (handler) {
      handler(dev);
      device_notify(dev, etTaskDone, NULL);
   }
}

/***
 * 6. 状态处理函数表初始化
 */

void device_init(Device *dev, const char *name)
{
   memset(dev, 0, sizeof(*dev));
   strncpy(dev->name, name, sizeof(dev->name) - 1);
   dev->state   = dsIdle;
   dev->battery = 100;
   
   /* 表驱动：把每个状态绑定到对应处理函数（回调） */
   dev->state_handlers[dsIdle]    = handle_idle;
   dev->state_handlers[dsRunning] = handle_running;
   dev->state_handlers[dsPaused]  = handle_paused;
   dev->state_handlers[dsError]   = handle_error;
}

/***
 * 7. 示例事件监听器回调
 */

static void logger_listener(Device *dev, EventType type, void *data)
{
   const char *names[] = {"状态变化", "任务完成", "发生错误"};
   
   printf("  [监听器-日志] %s 事件: %s", dev->name, names[type]);
   if (type == etStateChanged) {
      printf(" (旧状态=%d)", *(DeviceState *)data);
   } else if (type == etErrorOccurred) {
      printf(" (原因=%s)", (const char *)data);
   }
   printf("\n");
}

static void alarm_listener(Device *dev, EventType type, void *data)
{
   if (type == etErrorOccurred) {
      printf("  [监听器-告警] %s 触发告警：%s\n", dev->name, (const char *)data);
   }
}

/***
 * 8. 主函数演示
 */

int main(void)
{
   Device dev;
   device_init(&dev, "SmartSensor-01");
   
   /* 注册两个事件监听器回调 */
   device_add_listener(&dev, logger_listener);
   device_add_listener(&dev, alarm_listener);
   
   printf("\n---- 初始状态 ----\n");
   dev.state_handlers[dev.state](&dev);
   
   printf("\n---- 启动设备 ----\n");
   device_set_state(&dev, dsRunning);
   
   printf("\n---- 暂停设备 ----\n");
   device_set_state(&dev, dsPaused);
   
   printf("\n---- 继续运行（多次以耗尽电量）----\n");
   device_set_state(&dev, dsRunning);
   for (int i = 0; i < 5; i++) {
      device_set_state(&dev, dsIdle);
      device_set_state(&dev, dsRunning);
   }
   
   printf("\n---- 进入故障状态 ----\n");
   device_set_state(&dev, dsError);
   
   return 0;
}
