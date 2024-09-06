/**
 * @file    colink_list.h
 * @brief   该文件描述了colink链表的一些API和数据结构
 * 
 * @author  zhuolingmin (lingmin.zhuo@itead.cc)
 * @date    2022-03-01
 * 
 * @copyright Copyright (c) 2022  深圳松诺技术有限公司
 * 
 * @par 修改日志
 * Date      |Version|Author          |Description
 * ----------|-------|----------------|--------------
 * 2022-03-01|1.0.0  |zhuolingmin     |创建
 */


#ifndef COLINK_LIST_H
#define COLINK_LIST_H

#include "colink_typedef.h"
#include "colink_sysadapter.h"


/**
 * @brief   链表节点的数据结构
 * 
 * 
 * @author  zhuolingmin (lingmin.zhuo@itead.cc)
 * @date    2022-03-01
 */
typedef struct node
{
    uint8_t *pbase;
    uint16_t size;

    struct node *next_node;
}ListNode;

/**
 * @brief   链表的数据信息
 * 
 * 
 * @author  zhuolingmin (lingmin.zhuo@itead.cc)
 * @date    2022-03-01
 */
typedef struct
{
    ListNode *head;
    
    uint16_t node_num;
    uint16_t node_max_num;
}colinkList;


/**
 * @brief   链表初始化
 * 
 * @param[in]   list            需创建的数据链表，用于存储需要的信息
 * @param[in]   node_max_num    设置链表的节点
 * @return  true                初始化成功
 * @return  false               初始化失败
 * 
 * @author  zhuolingmin (lingmin.zhuo@itead.cc)
 * @date    2022-03-01
 */
bool colinkListInit(colinkList *list, uint16_t node_max_num);

/**
 * @brief 设置链表消息最大数量
 * 
 * @param[in]   list            链表头
 * @param[in]   node_max_num    设置链表的节点最大数量
 * @return  true                初始化成功
 * @return  false               初始化失败
 * 
 * @return true 
 * @return false 
 * 
 * @author caesar (caesar.cen@itead.cc)
 * @date 2022-07-18
 */
bool colinkListListMaxNumSet(colinkList *list, uint16_t node_max_num);

/**
 * @brief   为链表添加节点信息
 * 
 * @param[in]   list    待添加节点的链表
 * @param[in]   node    待添加节点数据
 * @return  true        添加节点成功
 * @return  false       添加节点失败
 * 
 * @author  zhuolingmin (lingmin.zhuo@itead.cc)
 * @date    2022-03-01
 */
bool colinkListAddNode(colinkList *list, ListNode *node);


/**
 * @brief   将新节点信息添加在链表的第二个节点上
 * 
 * @param[in]   list    待添加节点的链表
 * @param[in]   node    待添加节点数据
 * @return  true        添加节点成功
 * @return  false       添加节点失败
 * 
 * @author  zhuolingmin (lingmin.zhuo@itead.cc)
 * @date    2022-03-01
 */
bool colinkListAddFirstNode(colinkList *list, ListNode *node);


/**
 * @brief   删除链表中的节点
 * 
 * @param[in]   list    待删除节点的链表
 * @param[in]   node    待删除节点数据
 * @return  true        删除节点成功
 * @return  false       删除节点失败
 * 
 * @author  zhuolingmin (lingmin.zhuo@itead.cc)
 * @date    2022-03-01
 */
bool colinkListDelNode(colinkList *list, ListNode *node);


/**
 * @brief   获取链表节点的个数
 * 
 * @param[in]   list        待获取节点个数的链表
 * @return  uint16_t        返回链表中的个数
 * 
 * @author  zhuolingmin (lingmin.zhuo@itead.cc)
 * @date    2022-03-01
 */
uint16_t colinkListGetNodeNum(colinkList *list);


/**
 * @brief   从链表中获取指定的节点数据
 * 
 * @param[in]   list        待获取节点数据的链表
 * @param[in]   index       指定链表中节点的序号
 * @return  ListNode*       待获取的节点数据
 * 
 * @author  zhuolingmin (lingmin.zhuo@itead.cc)
 * @date    2022-03-01
 */
ListNode *colinkListGetNodeFromIndex(colinkList *list, uint16_t index);

#endif /* COLINK_LIST_H */
