const mongoose = require('mongoose');
const Schema = mongoose.Schema;
require('mongoose-long')(mongoose);

const Rule = new Schema({
  rule_id: { $type: String, required: true },
  apn: { $type: String, required: true },
  rating_group: Schema.Types.Long,
  service_identifier: Schema.Types.Long,
  charging_type: { $type: String, required: true },
  unit: String,
  quota_per_grant: Schema.Types.Long,
  validity_time: Number,
  volume_threshold: Schema.Types.Long,
  priority: Number,
  status: { $type: String, default: 'active' }
}, { _id: false, typeKey: '$type' });

const TariffPlan = new Schema({
  plan_id: { $type: String, unique: true, required: true },
  status: { $type: String, default: 'active' },
  quota_per_grant: Schema.Types.Long,
  validity_time: Number,
  volume_threshold: Schema.Types.Long,
  rules: [Rule],
  created_at: Date,
  updated_at: Date
}, { typeKey: '$type', versionKey: false });

module.exports = mongoose.model('TariffPlan', TariffPlan, 'ocs_tariff_plans');
