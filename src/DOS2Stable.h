#pragma once
// Cong tac "Chay nhu v3.23" (khoa stable_v323, mac dinh tat, doc mot lan luc mo game).
// Bat len thi moi phan them tu v3.24 tro di bi bo qua, bat ke cong tac rieng cua no dang bat hay tat.
// QUY TAC: phan moi nao cung phai hoi NewOn() thay vi boolForKey:, va phai tat duoc luc chay (khong va cung vao file chay).
#import <Foundation/Foundation.h>
static BOOL gStable = NO;
static BOOL NewOn(NSUserDefaults *ud, NSString *key) { return !gStable && [ud boolForKey:key]; }
