// Included inside execution::tests in exported, test-only copies of both revisions.
// The pinned helpers set up the instrument, account and emitter. Only the order
// submission and acceptance are preconditions; the dispatcher handles both frames.
#[test]
fn marketreplay_5429() {
    use serde_json::json;

    for (case, steps) in [
        ("terminal_first", "TF"),
        ("fill_first", "FT"),
        ("zero_fill", "T"),
    ] {
        let mut rig = dispatcher_rig("MR5429");
        register_identity(&rig);
        rig.dispatch.mark_accepted_emitted(rig.cloid);

        let mut order = dispatcher_test_order(&rig, LighterOrderStatus::CanceledNotEnoughLiquidity);
        order.time_in_force = LighterOrderTimeInForce::ImmediateOrCancel;
        order.order_expiry = 0;
        order.initial_base_amount = Decimal::from_str("0.1000").unwrap();
        order.base_size = 1000;
        let mut trade = dispatcher_test_trade(&rig, true);
        trade.bid_id = order.order_index;
        trade.bid_id_str = Some(order.order_id.clone());
        trade.is_maker_ask = true;
        trade.size = Decimal::from_str("0.0400").unwrap();
        trade.usd_amount = trade.size * trade.price;
        trade.timestamp = 1_777_941_383_899;
        trade.transaction_time = trade.timestamp * 1000;
        trade.block_height = order.block_height;
        if case != "zero_fill" {
            order.filled_base_amount = trade.size;
            order.filled_quote_amount = trade.usd_amount;
        }
        order.remaining_base_amount = Decimal::ZERO;

        let mut seq = 0;
        for (index, frame) in steps.chars().enumerate() {
            // Local delivery order and venue time are intentionally separate.
            let ts = UnixNanos::from(1_777_941_384_000_000_000u64 + index as u64 * 1_000_000);
            let input = match frame {
                'T' => {
                    dispatch_lighter_order(
                        &order,
                        &rig.dispatch,
                        &rig.emitter,
                        &rig.registry,
                        account_id(),
                        trader_id(),
                        ts,
                    );
                    json!({"kind": "terminal", "filled": order.filled_base_amount.to_string(),
                           "venue_ms": order.updated_at})
                }
                'F' => {
                    dispatch_lighter_trade(
                        &trade,
                        &rig.dispatch,
                        &rig.emitter,
                        &rig.registry,
                        account_id(),
                        trader_id(),
                        Some(TEST_ACCOUNT_INDEX_I64),
                        ts,
                    );
                    json!({"kind": "trade", "id": trade.trade_id, "qty": trade.size.to_string(),
                           "venue_ms": trade.timestamp})
                }
                _ => unreachable!(),
            };

            // Preserve empty drains, channel type and emission order. A reconciliation
            // report is a different observation from a direct OrderFilled callback.
            let mut published = Vec::new();
            for event in drain_events(&mut rig.rx) {
                println!("RAW {case} {frame} {event:?}");
                let mut row = match event {
                    ExecutionEvent::Order(OrderEventAny::Canceled(e)) => {
                        assert_eq!(e.client_order_id, rig.cloid);
                        json!({"kind": "OrderCanceled", "venue_ns": e.ts_event.as_u64()})
                    }
                    ExecutionEvent::Order(OrderEventAny::Filled(e)) => {
                        assert_eq!(e.client_order_id, rig.cloid);
                        json!({"kind": "OrderFilled", "trade": e.trade_id.to_string(),
                               "qty": e.last_qty.to_string(), "venue_ns": e.ts_event.as_u64()})
                    }
                    ExecutionEvent::Report(EngineExecutionReport::Fill(e)) => {
                        assert_eq!(e.venue_order_id.to_string(), order.order_id);
                        json!({"kind": "FillReport", "trade": e.trade_id.to_string(),
                               "qty": e.last_qty.to_string(), "venue_ns": e.ts_event.as_u64()})
                    }
                    other => panic!("unexpected publication {other:?}"),
                };
                seq += 1;
                row["seq"] = json!(seq);
                published.push(row);
            }
            println!(
                "MR5429 {}",
                json!({"case": case, "step": index + 1, "input": input,
                                         "published": published})
            );
        }
    }
}
